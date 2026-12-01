/*
 * CerezaPC cvk — the shader workers: nvnProgramSetShaders returns at once and the program's stages are made here.
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * One job per SetShaders call, holding a copy of the stages' code and constants (the game may reuse the memory). The
 * fragment stage is made first: the vertex stage then declares every output the fragment stage reads
 * (MxIn.force_out; Vulkan requires each fragment input to have a vertex output). A program reused with other stages
 * gets a new generation; a job of an older generation does not touch it.
 * Workers: half the CPU threads (at least 1, at most 8), below the game's threads in priority (nice).
 */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cvk_sh.h"
#include "os_proc.h"                /* os_cpu_count / os_worker_below_normal (Fase 8.1) */

#define CVK_SHQ_MAX_WORKERS 8

typedef struct {
    CvkStage st;
    uint8_t *code, *cdata;
} JobStage;

typedef struct Job {
    CvkProgram *prog;
    uint32_t gen;
    int has[6];
    JobStage js[6];
    struct Job *next;
} Job;

static pthread_mutex_t g_q_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_q_work = PTHREAD_COND_INITIALIZER, g_q_ready = PTHREAD_COND_INITIALIZER;
static Job *g_head, *g_tail;
static int g_workers;
static long g_jobs, g_stages_queued, g_stages_done, g_waits;

static uint8_t *copy_guest(uint64_t addr, uint32_t n) {
    if (!addr || !n) return NULL;
    uint8_t *p = malloc(n);
    if (p) memcpy(p, (const void *)(uintptr_t)addr, n);
    return p;
}

/* makes one stage; the vertex stage is told which outputs the fragment stage reads */
static CvkShader *make_stage(Job *j, int s, uint32_t force_out) {
    MxIn in;
    memset(&in, 0, sizeof in);                   /* the key hashes the struct: its padding must be zero */
    in.stage = s;
    if (s == MX_VERTEX) in.force_out = force_out;
    cvk_shader_input(&in, &j->js[s].st, j->js[s].code, j->js[s].cdata);
    int mine = 0;
    CvkShader *sh = cvk_shader_get(cvk_shader_key(&in), s, &mine);
    if (!sh) return NULL;
    if (mine) {
        cvk_shader_build(sh, &in);
    } else {
        cvk_shader_wait(sh);                     /* another worker makes the same stage */
    }
    return sh;
}

static void run_job(Job *j) {
    CvkShader *made[6] = {0};
    static const int order[6] = {MX_FRAGMENT, MX_VERTEX, MX_GEOMETRY, MX_TESS_CONTROL, MX_TESS_EVAL, MX_COMPUTE};
    for (int k = 0; k < 6; k++) {
        int s = order[k];
        if (!j->has[s]) continue;
        uint32_t frag_in = made[MX_FRAGMENT] && made[MX_FRAGMENT]->state == CVK_SH_READY ? made[MX_FRAGMENT]->meta.in_attr : 0;
        made[s] = make_stage(j, s, frag_in);
        if (s == MX_COMPUTE) cvk_pipe_prewarm_compute(made[s]);   /* its pipeline needs no draw state: start it now */
        cvk_gpl_prewarm(made[s]);                   /* vertex, fragment: its pipeline library (cvk_gpl.c) */
        if (made[s] && made[s]->state == CVK_SH_READY && (s == MX_VERTEX || s == MX_FRAGMENT))
            cvk_varcache_prewarm(made[s]->key, s, &j->js[s].st, j->js[s].code, j->js[s].cdata);
        __atomic_fetch_add(&g_stages_done, 1, __ATOMIC_RELAXED);
    }
    pthread_mutex_lock(&g_q_lock);
    if (j->prog->gen == j->gen) {
        memcpy(j->prog->sh, made, sizeof made);
        __atomic_store_n(&j->prog->ready, j->gen, __ATOMIC_RELEASE);
    }
    pthread_cond_broadcast(&g_q_ready);
    pthread_mutex_unlock(&g_q_lock);
    for (int s = 0; s < 6; s++) {
        free(j->js[s].code);
        free(j->js[s].cdata);
    }
    free(j);
}

static void *worker(void *arg) {
    (void)arg;
    if (os_worker_below_normal() == -1) { /* a lower priority is a wish: the workers run anyway */ }
    for (;;) {
        pthread_mutex_lock(&g_q_lock);
        while (!g_head) pthread_cond_wait(&g_q_work, &g_q_lock);
        Job *j = g_head;
        g_head = j->next;
        if (!g_head) g_tail = NULL;
        pthread_mutex_unlock(&g_q_lock);
        run_job(j);
    }
    return NULL;
}

static void start_workers(void) {
    long n = os_cpu_count() / 2;
    if (n < 1) n = 1;
    if (n > CVK_SHQ_MAX_WORKERS) n = CVK_SHQ_MAX_WORKERS;
    for (long i = 0; i < n; i++) {
        pthread_t t;
        if (pthread_create(&t, NULL, worker, NULL) == 0) {
            pthread_detach(t);
            g_workers++;
        }
    }
    LOG_I("CVK", "shader workers: %d", g_workers);
}

/* Called by nvnProgramSetShaders (a game thread) after the stages were read into p->st. */
void cvk_shq_submit(CvkProgram *p) {
    Job *j = calloc(1, sizeof *j);
    if (!j) return;
    int n = 0;
    for (int s = 0; s < 6; s++) {
        const CvkStage *st = &p->st[s];
        if (!st->valid) continue;
        j->has[s] = 1;
        j->js[s].st = *st;
        j->js[s].code = copy_guest(st->code, st->code_size);
        j->js[s].cdata = copy_guest(st->cdata, st->cdata_size);
        if (!j->js[s].code) j->has[s] = 0;
        n += j->has[s];
    }
    pthread_mutex_lock(&g_q_lock);
    if (!g_workers) start_workers();
    j->prog = p;
    j->gen = p->gen + 1;
    __atomic_store_n(&p->gen, j->gen, __ATOMIC_RELEASE);
    if (g_tail) g_tail->next = j; else g_head = j;
    g_tail = j;
    g_jobs++;
    g_stages_queued += n;
    pthread_cond_signal(&g_q_work);
    pthread_mutex_unlock(&g_q_lock);
}

/* Waits for the program's current stages (milestone M4 calls it before a draw needs them). */
int cvk_shq_wait(CvkProgram *p) {
    if (!p) return 0;
    uint32_t ready = __atomic_load_n(&p->ready, __ATOMIC_ACQUIRE);
    uint32_t gen = __atomic_load_n(&p->gen, __ATOMIC_ACQUIRE);
    if (gen && ready == gen) return 1;
    pthread_mutex_lock(&g_q_lock);
    if (p->ready != p->gen) {
        g_waits++;
        double t0 = cvk_now_ms();
        while (p->ready != p->gen) pthread_cond_wait(&g_q_ready, &g_q_lock);
        cvk_stall_add(CVK_STALL_WAIT, cvk_now_ms() - t0);
    }
    pthread_mutex_unlock(&g_q_lock);
    return 1;
}

void cvk_shq_progress(long *done, long *total) {
    *done = __atomic_load_n(&g_stages_done, __ATOMIC_RELAXED);
    *total = __atomic_load_n(&g_stages_queued, __ATOMIC_RELAXED);
}

void cvk_shq_report(FILE *out) {
    long done, total;
    cvk_shq_progress(&done, &total);
    fprintf(out, "cvk: shader jobs %ld (%ld of %ld stages done) on %d workers, %ld waits for a program\n", g_jobs, done,
            total, g_workers, g_waits);
}
