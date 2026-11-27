/*
 * CerezaPC cvk — pipelines from libraries (VK_EXT_graphics_pipeline_library, device option g_cvk.has_gpl).
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * The costly parts are compiled before a draw needs them: as a vertex or fragment stage is made by a shader worker
 * (cvk_shq.c), its pre-rasterization or fragment shader library is queued to the pipeline workers (cvk_pipeq.c). The
 * vertex input and fragment output parts compile nothing and are made at the draw. A draw whose four parts are ready
 * gets a fast-linked pipeline at once (well under a millisecond, nothing skipped) and the pipeline workers then link
 * the optimized one, which replaces it. Only when a part is missing (a stage made after the warm-up, a rare polygon
 * mode or depth clamp) is the pipeline made by a worker and its draws skipped meanwhile (cvk_pipe.c), the fallback.
 *
 * A library entry is made once by whoever claims it first; others wait for it. A worker only waits for an entry that
 * is being made (claimed), never for one still queued, so the workers cannot all wait on each other.
 */
#include <stdlib.h>
#include <string.h>

#include "cvk_pipekey.h"

#define CVK_GPL_BUCKETS 4096

typedef struct LibEntry {
    PipeKey key;                    /* the part's fields only (cvk_pipe_lib_key) */
    int part;
    VkPipeline lib;
    volatile int state;             /* cvk_pipeq.c state word: 0 not made yet, 1 made, -1 failed */
    int claimed, queued;            /* set once: by whoever makes it; when its prewarm job is queued */
    struct LibEntry *next;
} LibEntry;

typedef struct {
    PipeKey key;                    /* for the whole pipeline, if a part fails */
    LibEntry *lib[CVK_LIB_COUNT];
    VkPipeline *slot;
    volatile int *state;            /* NULL: an optimized link replacing a fast-linked pipeline */
} LinkJob;

static LibEntry *g_libs[CVK_GPL_BUCKETS];
static pthread_mutex_t g_lib_lock = PTHREAD_MUTEX_INITIALIZER;
static long g_made[CVK_LIB_COUNT], g_prewarmed[CVK_LIB_COUNT], g_missing[CVK_LIB_COUNT];
static long g_fast, g_queued, g_optimized, g_whole, g_prewarm_done;
static long g_pr_why[3];                        /* a missing pre-rasterization part: depth clamp, polygon mode, other */

static uint64_t hash(const void *p, size_t n) {
    const uint8_t *b = p;
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

/* the entry of a key's part, added if it is new (any thread) */
static LibEntry *lib_entry(int part, const PipeKey *k) {
    PipeKey lk;
    cvk_pipe_lib_key(part, k, &lk);
    LibEntry **bucket = &g_libs[(hash(&lk, sizeof lk) + (uint64_t)part) % CVK_GPL_BUCKETS];
    pthread_mutex_lock(&g_lib_lock);
    LibEntry *e = *bucket;
    while (e && (e->part != part || memcmp(&e->key, &lk, sizeof lk) != 0)) e = e->next;
    if (!e && (e = calloc(1, sizeof *e)) != NULL) {
        e->key = lk;
        e->part = part;
        e->next = *bucket;
        *bucket = e;
    }
    pthread_mutex_unlock(&g_lib_lock);
    return e;
}

static VkPipelineLayout lib_layout(const LibEntry *e) {
    const CvkLayout *l = NULL;
    if (e->part == CVK_LIB_PR) l = cvk_layout_lib(e->key.vsh, MX_VERTEX);
    if (e->part == CVK_LIB_FS) l = cvk_layout_lib(e->key.fsh, MX_FRAGMENT);
    return l ? l->layout : VK_NULL_HANDLE;       /* vertex input, fragment output: no layout */
}

/* makes the entry if nobody has claimed it; returns its state (0 only if wait is 0 and someone else is making it) */
static int lib_make(LibEntry *e, int wait) {
    int st = __atomic_load_n(&e->state, __ATOMIC_ACQUIRE);
    if (st) return st;
    if (!__atomic_exchange_n(&e->claimed, 1, __ATOMIC_ACQ_REL)) {
        int needs_layout = e->part == CVK_LIB_PR || e->part == CVK_LIB_FS;
        VkPipelineLayout layout = lib_layout(e);
        e->lib = needs_layout && !layout ? VK_NULL_HANDLE : cvk_pipe_build_lib(e->part, &e->key, layout);
        if (e->lib) __atomic_fetch_add(&g_made[e->part], 1, __ATOMIC_RELAXED);
        cvk_pipeq_done(&e->state, e->lib ? 1 : -1);
    }
    return wait ? cvk_pipeq_wait(&e->state, -1) : __atomic_load_n(&e->state, __ATOMIC_ACQUIRE);
}

static void lib_job(void *arg) {
    lib_make(arg, 0);                            /* already claimed: someone else is making it */
    __atomic_fetch_add(&g_prewarm_done, 1, __ATOMIC_RELAXED);
}

/* the first-start screen (cvk_prep.c) waits for these as for the stages */
void cvk_gpl_progress(long *done, long *total) {
    *done = __atomic_load_n(&g_prewarm_done, __ATOMIC_RELAXED);
    *total = __atomic_load_n(&g_prewarmed[CVK_LIB_PR], __ATOMIC_RELAXED) +
             __atomic_load_n(&g_prewarmed[CVK_LIB_FS], __ATOMIC_RELAXED);
}

/* a shader worker, as a vertex or fragment stage is made: its library for the usual state (filled polygons, no depth
 * clamp; the rest of the state is in the other parts or dynamic) */
void cvk_gpl_prewarm(const CvkShader *sh) {
    if (!g_cvk.has_gpl || !sh || sh->state != CVK_SH_READY) return;
    if (sh->stage != MX_VERTEX && sh->stage != MX_FRAGMENT) return;
    PipeKey k;
    memset(&k, 0, sizeof k);
    int part = sh->stage == MX_VERTEX ? CVK_LIB_PR : CVK_LIB_FS;
    if (part == CVK_LIB_PR) {
        k.vsh = sh;
        k.vs = sh->module;
        k.polygon = VK_POLYGON_MODE_FILL;
        k.clip_neg = (uint32_t)cvk_pipe_clip_neg();
    } else {
        k.fsh = sh;
        k.fs = sh->module;
    }
    LibEntry *e = lib_entry(part, &k);           /* the same stage comes again for every program that uses it */
    if (!e || __atomic_exchange_n(&e->queued, 1, __ATOMIC_ACQ_REL)) return;
    __atomic_fetch_add(&g_prewarmed[part], 1, __ATOMIC_RELAXED);
    if (!cvk_pipeq_run(CVK_PIPEQ_LATER, lib_job, e)) lib_job(e);   /* counted done either way */
}

/* a pipeline worker: every part (made here if nobody has started it), then the optimized link; a part that fails
 * gives the whole pipeline instead */
static void link_job(void *arg) {
    LinkJob *j = arg;
    VkPipeline libs[CVK_LIB_COUNT];
    int ok = 1;
    for (int i = 0; i < CVK_LIB_COUNT; i++) {
        ok = lib_make(j->lib[i], 1) == 1 && ok;
        libs[i] = j->lib[i]->lib;
    }
    VkPipeline p = ok ? cvk_pipe_link(libs, j->key.lay->layout, 1) : VK_NULL_HANDLE;
    if (p) {
        __atomic_fetch_add(&g_optimized, 1, __ATOMIC_RELAXED);
    } else if (j->state) {
        p = cvk_pipe_build(&j->key);
        __atomic_fetch_add(&g_whole, 1, __ATOMIC_RELAXED);
    }
    /* shortcut: the replaced fast-linked pipeline is not destroyed (a command buffer may still use it); a few per
     * pipeline, kept until exit */
    if (p) __atomic_store_n(j->slot, p, __ATOMIC_RELEASE);
    if (j->state) cvk_pipeq_done(j->state, p ? 1 : -1);
    free(j);
}

/* the submitting thread (cvk_pipe_get), for a key not seen before */
int cvk_gpl_pipeline(const PipeKey *k, VkPipeline *slot, volatile int *state) {
    if (!g_cvk.has_gpl) return -1;
    LinkJob *j = calloc(1, sizeof *j);
    if (!j) return -1;
    j->key = *k;
    j->slot = slot;
    int ready = 1;
    for (int i = 0; i < CVK_LIB_COUNT; i++) {
        j->lib[i] = lib_entry(i, k);
        int st = !j->lib[i] ? -1 : (i == CVK_LIB_VI || i == CVK_LIB_FO) ? lib_make(j->lib[i], 1)
                                                                         : __atomic_load_n(&j->lib[i]->state, __ATOMIC_ACQUIRE);
        if (st < 0) {
            free(j);
            return -1;
        }
        if (st == 0) {
            g_missing[i]++;
            if (i == CVK_LIB_PR) g_pr_why[k->depth_clamp ? 0 : k->polygon != VK_POLYGON_MODE_FILL ? 1 : 2]++;
            ready = 0;
        }
    }
    if (ready) {
        VkPipeline libs[CVK_LIB_COUNT];
        for (int i = 0; i < CVK_LIB_COUNT; i++) libs[i] = j->lib[i]->lib;
        double t0 = cvk_now_ms();
        VkPipeline p = cvk_pipe_link(libs, k->lay->layout, 0);
        cvk_stall_add(CVK_STALL_PIPE, cvk_now_ms() - t0);
        if (!p) {
            free(j);
            return -1;
        }
        *slot = p;
        cvk_pipeq_done(state, 1);
        g_fast++;
        if (!cvk_pipeq_run(CVK_PIPEQ_LATER, link_job, j)) free(j);     /* the optimized one (state NULL: keeps this) */
        return 1;
    }
    j->state = state;
    g_queued++;
    if (!cvk_pipeq_run(CVK_PIPEQ_NOW, link_job, j)) {
        free(j);
        return -1;
    }
    return 0;
}

void cvk_gpl_report(FILE *out) {
    if (!g_cvk.has_gpl) {
        fprintf(out, "cvk: pipeline libraries: off\n");
        return;
    }
    fprintf(out, "cvk: pipeline libraries made: vertex input %ld, pre-rasterization %ld (%ld before a draw), fragment shader "
                 "%ld (%ld before a draw), fragment output %ld\n", g_made[0], g_made[1], g_prewarmed[1], g_made[2],
            g_prewarmed[2], g_made[3]);
    fprintf(out, "cvk: pipelines from libraries: %ld fast-linked at the draw, %ld left to a worker (missing parts: "
                 "pre-rasterization %ld [depth clamp %ld, polygon mode %ld, other %ld], fragment shader %ld), %ld "
                 "optimized links, %ld whole after a failed part\n", g_fast, g_queued, g_missing[1], g_pr_why[0],
            g_pr_why[1], g_pr_why[2], g_missing[2], g_optimized, g_whole);
}
