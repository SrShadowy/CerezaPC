/*
 * CerezaPC cvk — pipelines by key: descriptor layouts per stage pair, vertex input, graphics and compute pipelines.
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * A new graphics pipeline comes first from pipeline libraries made before the draw (cvk_gpl.c: a fast link, nothing
 * skipped). Only when that cannot make it (a part still missing, no library support) is it made by the pipeline
 * workers (cvk_pipeq.c), the fallback: the draw waits for it a little (a hit in the driver's cache takes well under a
 * millisecond) and is skipped while it is still being made. CVK_PIPE_ASYNC=0 makes those at the draw instead.
 * Compute pipelines are never skipped: each is started as its compute stage is made (cvk_shq.c). The create infos
 * are in cvk_pipebuild.c.
 */
#include <stdlib.h>
#include <string.h>

#include "cvk_pipekey.h"

#define CVK_PIPE_BUCKETS 4096
#define CVK_ZERO_BINDING 16         /* the vertex binding of the zero buffer: attributes the game left unbound */
#define CVK_PIPE_WAIT_MS 4.0        /* waiting for new pipelines, at most this much ... */
#define CVK_PIPE_WINDOW_MS 16.0     /* ... in this much time (about a frame); then their draws are skipped */

typedef struct PipeEntry {
    PipeKey key;
    CvkPipe p;
    volatile int state;             /* cvk_pipeq.c state word: 0 being made, 1 made, -1 failed */
    struct PipeEntry *next;
} PipeEntry;

static PipeEntry *g_pipes[CVK_PIPE_BUCKETS];
static CvkLayout *g_layouts[CVK_PIPE_BUCKETS];
static pthread_mutex_t g_lay_lock = PTHREAD_MUTEX_INITIALIZER;   /* layouts: the submitting thread and the workers */
static long g_npipes, g_nlayouts, g_failed_layout, g_divisor, g_async_skips;

/* the key's hash, 8 bytes a step (the key is ~650 bytes, hashed at every draw: byte by byte it cost ~0.6 us a draw) */
static uint64_t key_hash(const void *p, size_t n) {
    const uint8_t *b = p;
    uint64_t h = 0x9e3779b97f4a7c15ull;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t w;
        memcpy(&w, b + i, 8);
        h = (h ^ w) * 0xff51afd7ed558ccdull;
        h ^= h >> 32;
    }
    for (; i < n; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

static void add(CvkLayout *l, int set, uint16_t binding, int stage, int kind, int index, int smp) {
    if (l->nb[set] >= 64) return;
    CvkBinding *b = &l->b[set][l->nb[set]++];
    b->binding = binding;
    b->stage = (uint8_t)stage;
    b->kind = (uint8_t)kind;
    b->index = (uint8_t)index;
    b->smp = (uint8_t)smp;
}

static VkShaderStageFlags stage_flag(int s) {
    return s == 0 ? VK_SHADER_STAGE_VERTEX_BIT : s == 5 ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
}

static void layout_bindings(CvkLayout *l, const CvkShader *sh) {
    const MxOut *m = &sh->meta;
    int s = sh->stage;
    unsigned base = CVK_SH_STRIDE * (unsigned)s;
    for (int n = 0; n < 18; n++) {                       /* c0: compute only (graphics stages never read it) */
        if (m->cbufs >> n & 1) add(l, CVK_SET_OF(0, s), (uint16_t)(base + (unsigned)n), s, CVK_B_CBUF, n, 0);
    }
    for (int k = 0; k < 16; k++) {
        if (m->ssbos >> k & 1) add(l, CVK_SET_OF(0, s), (uint16_t)(base + CVK_SH_SSBO + (unsigned)k), s, CVK_B_SSBO, k, 0);
    }
    for (int k = 0; k < m->nsmp; k++) add(l, CVK_SET_OF(1, s), m->smp[k].binding, s, CVK_B_TEX, m->smp[k].unit, k);
    for (int k = 0; k < 8; k++) {
        if (m->images >> k & 1) add(l, CVK_SET_OF(1, s), (uint16_t)(base + CVK_SH_IMAGE + (unsigned)k), s, CVK_B_IMAGE, k, 0);
    }
}

static VkDescriptorSetLayout set_layout(CvkLayout *l, int set, uint32_t max_dyn) {
    VkDescriptorSetLayoutBinding b[64];
    uint32_t dyn_used = 0;
    for (int i = 0; i < l->nb[set]; i++) {
        const CvkBinding *x = &l->b[set][i];
        static const VkDescriptorType type[4] = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                 VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
        VkDescriptorType dt = type[x->kind];
        if (x->kind == CVK_B_CBUF && x->index >= 3 && x->index < 17 && dyn_used < max_dyn) {
            dt = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
            l->dyn_mask[set] |= 1ull << (i & 63);
            dyn_used++;
        }
        b[i] = (VkDescriptorSetLayoutBinding){.binding = x->binding, .descriptorType = dt, .descriptorCount = 1,
                                              .stageFlags = stage_flag(x->stage)};
    }
    VkDescriptorSetLayoutCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                          .bindingCount = (uint32_t)l->nb[set], .pBindings = b};
    VkDescriptorSetLayout out = VK_NULL_HANDLE;
    vkCreateDescriptorSetLayout(g_cvk.dev, &ci, NULL, &out);
    return out;
}

/* one layout per (vertex, fragment) module pair, per compute module (fs NULL), or per graphics stage alone (lib 1
 * vertex, 2 fragment: a pipeline library's, the other stage's sets left out); push constants: the MXPC block. With
 * pipeline libraries every graphics layout has independent sets, so a pair's layout links the stages' libraries. */
static const CvkLayout *layout_get_locked(const CvkShader *vs, const CvkShader *fs, int lib) {
    uint64_t h = (uint64_t)(uintptr_t)vs * 31u + (uint64_t)(uintptr_t)fs + (uint64_t)lib;
    CvkLayout **bucket = &g_layouts[(h >> 4) % CVK_PIPE_BUCKETS];
    for (CvkLayout *l = *bucket; l; l = l->next) {
        if (l->vs == vs && l->fs == fs && l->lib == lib) return l;
    }
    CvkLayout *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    l->vs = vs;
    l->fs = fs;
    l->lib = lib;
    if (vs) layout_bindings(l, vs);
    if (fs) layout_bindings(l, fs);
    int compute = vs && vs->stage == MX_COMPUTE;
    l->nsets = compute ? 2 : CVK_SETS;           /* graphics: the fragment sets even without a fragment stage */
    int sets_ok = 1;
    uint32_t max_dyn = g_cvk.props.limits.maxDescriptorSetStorageBuffersDynamic / (compute ? 1u : 2u);
    for (int i = 0; i < l->nsets; i++) {
        int other = (lib == 1 && i >= 2) || (lib == 2 && i < 2);
        l->set[i] = other ? VK_NULL_HANDLE : set_layout(l, i, (i & 1) ? 0u : max_dyn);
        sets_ok = sets_ok && (other || l->set[i]);
    }
    VkPushConstantRange pc = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 24};   /* MXPC with mx_fcs */
    VkPipelineLayoutCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                     .flags = !compute && g_cvk.has_gpl ? VK_PIPELINE_LAYOUT_CREATE_INDEPENDENT_SETS_BIT_EXT : 0,
                                     .setLayoutCount = (uint32_t)l->nsets, .pSetLayouts = l->set,
                                     .pushConstantRangeCount = compute ? 0u : 1u, .pPushConstantRanges = &pc};
    if (!sets_ok || vkCreatePipelineLayout(g_cvk.dev, &ci, NULL, &l->layout) != VK_SUCCESS) {
        if (g_failed_layout++ < 4) {
            LOG_W("CVK", "pipeline layout of a stage pair failed (%d + %d + %d + %d bindings)", l->nb[0], l->nb[1], l->nb[2],
                  l->nb[3]);
        }
        free(l);
        return NULL;
    }
    l->next = *bucket;
    *bucket = l;
    g_nlayouts++;
    return l;
}

const CvkLayout *cvk_layout_get(const CvkShader *vs, const CvkShader *fs) {
    pthread_mutex_lock(&g_lay_lock);
    const CvkLayout *l = layout_get_locked(vs, fs, 0);
    pthread_mutex_unlock(&g_lay_lock);
    return l;
}

const CvkLayout *cvk_layout_lib(const CvkShader *sh, int stage) {
    pthread_mutex_lock(&g_lay_lock);
    const CvkLayout *l = stage == MX_VERTEX ? layout_get_locked(sh, NULL, 1) : layout_get_locked(NULL, sh, 2);
    pthread_mutex_unlock(&g_lay_lock);
    return l;
}

int cvk_pipe_clip_neg(void) {
    return cvk_depth_mode() == 0 && g_cvk.has_clip_control;
}

int cvk_vertex_input(const CvkShader *vs, const CvkDrawState *s, VkVertexInputAttributeDescription *attr, uint32_t *nattr,
                     VkVertexInputBindingDescription *bind, uint32_t *nbind, uint32_t *int_attrs, uint32_t *sint_attrs) {
    uint32_t used_streams = 0, zero = 0;
    *nattr = *nbind = *int_attrs = *sint_attrs = 0;
    for (uint32_t n = 0; n < 16; n++) {
        if (!(vs->meta.in_attr >> n & 1)) continue;
        uint32_t v = s->vattr[n], stream = (v >> 8) & 31;
        int kind = 0;
        VkFormat f = (v & 0xff) ? cvk_vertex_format((int)(v & 0xff), &kind) : VK_FORMAT_UNDEFINED;
        if (f == VK_FORMAT_UNDEFINED || stream >= 16) {        /* unbound: zeros from the zero buffer */
            attr[(*nattr)++] = (VkVertexInputAttributeDescription){n, CVK_ZERO_BINDING, VK_FORMAT_R32G32B32A32_SFLOAT, 0};
            zero = 1;
            continue;
        }
        attr[(*nattr)++] = (VkVertexInputAttributeDescription){n, stream, f, v >> 14};
        used_streams |= 1u << stream;
        if (kind) *int_attrs |= 1u << n;
        if (kind == 2) *sint_attrs |= 1u << n;
    }
    for (uint32_t st = 0; st < 16; st++) {
        if (!(used_streams >> st & 1)) continue;
        uint32_t div = s->vstream[st][1];
        if (div > 1) g_divisor++;                  /* shortcut: a divisor above 1 is read as 1 (none seen) */
        bind[(*nbind)++] = (VkVertexInputBindingDescription){st, s->vstream[st][0],
                                                             div ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX};
    }
    if (zero) bind[(*nbind)++] = (VkVertexInputBindingDescription){CVK_ZERO_BINDING, 0, VK_VERTEX_INPUT_RATE_VERTEX};
    return (int)used_streams;
}

static VkPrimitiveTopology topology(uint32_t mode) {
    static const VkPrimitiveTopology t[15] = {
        VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_LINE_STRIP, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN, VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_LINE_STRIP_WITH_ADJACENCY, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP_WITH_ADJACENCY, VK_PRIMITIVE_TOPOLOGY_PATCH_LIST};
    return mode < 15 ? t[mode] : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;   /* line loop, quads: indices made by cvk_draw.c */
}

static void make_key(PipeKey *k, const CvkPipeIn *in, const CvkDrawState *s, const CvkLayout *lay) {
    memset(k, 0, sizeof *k);
    k->lay = lay;
    k->vsh = in->vs;
    k->fsh = in->fs;
    k->vs = in->vs->module;
    k->fs = in->fs ? in->fs->module : VK_NULL_HANDLE;
    uint32_t ia, sa;
    cvk_vertex_input(in->vs, s, k->attr, &k->nattr, k->bind, &k->nbind, &ia, &sa);
    k->topology = (uint32_t)topology(in->mode);
    k->polygon = s->poly[2] == 0 ? VK_POLYGON_MODE_POINT : s->poly[2] == 1 ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    k->depth_clamp = s->depth_clamp && g_cvk.has_depth_clamp && !g_cvk.has_dyn_clamp;   /* dynamic: set by the draw */
    k->clip_neg = (uint32_t)cvk_pipe_clip_neg();
    k->samples = (uint32_t)(in->samples > 0 ? in->samples : 1);
    k->a2c = s->ms[1] & 1;
    k->sample_mask = s->sample_mask;
    k->logic_op = s->color[1] != 3 && g_cvk.has_logic_op ? s->color[1] : 3;
    k->ncolor = (uint32_t)in->ncolor;
    memcpy(k->color, in->color, sizeof k->color);
    k->depth = in->depth;
    for (uint32_t i = 0; i < k->ncolor; i++) {
        memcpy(k->blend[i], s->blend[i], 8);
        k->blend[i][7] = 0;
    }
    k->blend_on = s->color[0] & ((1u << k->ncolor) - 1u);
    k->chanmask = k->ncolor >= 8 ? s->chanmask : s->chanmask & ((1u << (4 * k->ncolor)) - 1u);
}

/* a pipeline worker: the key was copied into the entry, the modules and the layout are never destroyed */
static void build_job(void *arg) {
    PipeEntry *e = arg;
    e->p.pipe = cvk_pipe_build(&e->key);
    cvk_pipeq_done(&e->state, e->p.pipe ? 1 : -1);
}

static int async_on(void) {
    static int on = -1;                          /* read once: getenv is not for the draw path */
    if (on < 0) {
        const char *v = getenv("CVK_PIPE_ASYNC");
        on = !(v && v[0] == '0');
        LOG_I("CVK", "pipelines: %s", on ? "made by the pipeline workers (a new one may skip its draw for a few frames)"
                                         : "made at the draw (CVK_PIPE_ASYNC=0)");
    }
    return on;
}

/* a pipeline still being made: wait for it from a small budget per frame, then skip its draw (the submitting thread) */
static const CvkPipe *ready_or_skip(PipeEntry *e) {
    static double window_t0, spent;
    int st = __atomic_load_n(&e->state, __ATOMIC_ACQUIRE);
    if (st == 0) {
        double now = cvk_now_ms();
        if (now - window_t0 > CVK_PIPE_WINDOW_MS) {
            window_t0 = now;
            spent = 0;
        }
        if (spent < CVK_PIPE_WAIT_MS) {
            st = cvk_pipeq_wait(&e->state, CVK_PIPE_WAIT_MS - spent);
            double took = cvk_now_ms() - now;
            spent += took;
            cvk_stall_add(CVK_STALL_PIPE, took);
        }
        if (st == 0) g_async_skips++;
    }
    return st == 1 ? &e->p : NULL;
}

/* shortcut: one lock-free table; entries are added on the submitting thread under g_cvk.lock, the workers only fill
 * an entry's pipeline and state; a failed key stays in the table and is not tried again */
const CvkPipe *cvk_pipe_get(const CvkPipeIn *in, const CvkDrawState *s) {
    if (!in->vs || in->vs->state != CVK_SH_READY || (in->fs && in->fs->state != CVK_SH_READY)) return NULL;
    static struct { const CvkShader *vs, *fs; const CvkLayout *lay; } lcache[1024];
    size_t li = (size_t)((((uintptr_t)in->vs >> 4) ^ ((uintptr_t)in->fs >> 4) * 0x9e3779b97f4a7c15ull) & 1023u);
    const CvkLayout *lay = (lcache[li].vs == in->vs && lcache[li].fs == in->fs) ? lcache[li].lay : NULL;
    if (!lay) {
        lay = cvk_layout_get(in->vs, in->fs);
        if (!lay) return NULL;
        lcache[li].vs = in->vs;
        lcache[li].fs = in->fs;
        lcache[li].lay = lay;
    }
    PipeKey k;
    make_key(&k, in, s, lay);
    if (in->depth != VK_FORMAT_UNDEFINED && (cvk_aspect(in->depth) & VK_IMAGE_ASPECT_STENCIL_BIT)) k.stencil = in->depth;
    if (in->depth != VK_FORMAT_UNDEFINED && !(cvk_aspect(in->depth) & VK_IMAGE_ASPECT_DEPTH_BIT)) k.depth = VK_FORMAT_UNDEFINED;
    static PipeEntry *last;                      /* the draws in a row often keep one state: one compare, no hash */
    if (last && memcmp(&last->key, &k, sizeof k) == 0) return ready_or_skip(last);
    PipeEntry **bucket = &g_pipes[key_hash(&k, sizeof k) % CVK_PIPE_BUCKETS];
    for (PipeEntry *e = *bucket; e; e = e->next) {
        if (memcmp(&e->key, &k, sizeof k) == 0) {
            last = e;
            return ready_or_skip(e);
        }
    }
    PipeEntry *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->key = k;
    e->p.lay = lay;
    e->next = *bucket;
    *bucket = e;
    g_npipes++;
    if (cvk_gpl_pipeline(&e->key, &e->p.pipe, &e->state) >= 0) return ready_or_skip(e);
    if (!async_on() || !cvk_pipeq_run(CVK_PIPEQ_NOW, build_job, e)) {
        double t0 = cvk_now_ms();
        build_job(e);                            /* at the draw, as before */
        cvk_stall_add(CVK_STALL_PIPE, cvk_now_ms() - t0);
    }
    return ready_or_skip(e);
}

/* compute: one pipeline per module; entries are added by the submitting thread and by the shader workers (prewarm) */
typedef struct CompEntry { const CvkShader *cs; CvkPipe p; volatile int state; int claimed; struct CompEntry *next; } CompEntry;
static CompEntry *g_comp[256];
static pthread_mutex_t g_comp_lock = PTHREAD_MUTEX_INITIALIZER;
static long g_ncomp, g_failed_comp, g_comp_prewarmed;

/* made by whoever claims it first: the prewarm job, or the dispatch itself when the job has not started yet */
static void comp_job(void *arg) {
    CompEntry *e = arg;
    if (__atomic_exchange_n(&e->claimed, 1, __ATOMIC_ACQ_REL)) return;
    VkPipeline p = VK_NULL_HANDLE;
    e->p.lay = cvk_layout_get(e->cs, NULL);
    if (e->p.lay) {
        VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                          .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                    .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = e->cs->module,
                                                    .pName = "main"},
                                          .layout = e->p.lay->layout};
        if (vkCreateComputePipelines(g_cvk.dev, cvk_pipeq_cache(), 1, &ci, NULL, &p) != VK_SUCCESS) {
            p = VK_NULL_HANDLE;
            if (__atomic_fetch_add(&g_failed_comp, 1, __ATOMIC_RELAXED) < 4) LOG_W("CVK", "vkCreateComputePipelines failed");
        }
    }
    e->p.pipe = p;
    cvk_pipeq_done(&e->state, p ? 1 : -1);
}

/* the module's entry; *mine = 1: it was just added and the caller has its pipeline made */
static CompEntry *comp_entry(const CvkShader *cs, int *mine) {
    *mine = 0;
    pthread_mutex_lock(&g_comp_lock);
    CompEntry **bucket = &g_comp[((uintptr_t)cs >> 4) % 256];
    CompEntry *e = *bucket;
    while (e && e->cs != cs) e = e->next;
    if (!e && (e = calloc(1, sizeof *e)) != NULL) {
        e->cs = cs;
        e->next = *bucket;
        *bucket = e;
        g_ncomp++;
        *mine = 1;
    }
    pthread_mutex_unlock(&g_comp_lock);
    return e;
}

void cvk_pipe_prewarm_compute(const CvkShader *cs) {
    int mine;
    if (!cs || cs->state != CVK_SH_READY) return;
    CompEntry *e = comp_entry(cs, &mine);
    if (!e || !mine) return;
    __atomic_fetch_add(&g_comp_prewarmed, 1, __ATOMIC_RELAXED);
    if (!cvk_pipeq_run(CVK_PIPEQ_NOW, comp_job, e)) comp_job(e);
}

/* a dispatch is never skipped for its pipeline: it makes it if nobody has started, else waits for whoever is making
 * it (never for a job still in the queue) */
const CvkPipe *cvk_pipe_compute(const CvkShader *cs) {
    int mine;
    if (!cs || cs->state != CVK_SH_READY) return NULL;
    CompEntry *e = comp_entry(cs, &mine);
    if (!e) return NULL;
    double t0 = cvk_now_ms();
    comp_job(e);
    int st = cvk_pipeq_wait(&e->state, -1);
    cvk_stall_add(CVK_STALL_COMP, cvk_now_ms() - t0);
    return st == 1 ? &e->p : NULL;
}

void cvk_pipe_report(FILE *out) {
    fprintf(out, "cvk: compute pipelines %ld (%ld failed, %ld started as their stage was made)\n", g_ncomp, g_failed_comp,
            g_comp_prewarmed);
    fprintf(out, "cvk: pipelines %ld, layouts %ld (%ld failed), instance divisors above 1: %ld\n", g_npipes, g_nlayouts,
            g_failed_layout, g_divisor);
    cvk_pipebuild_report(out);
    cvk_gpl_report(out);
    fprintf(out, "cvk: draws skipped while their pipeline was being made: %ld\n", g_async_skips);
    cvk_pipeq_report(out);
}
