/*
 * CerezaPC cvk — shader modules: translation, compilation, the SPIR-V disk cache.
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * A stage is identified by a 64-bit hash of everything its module depends on: the code and its constants, the
 * translation inputs (cvk_shader_input) and the translator itself (CVK_MX_STAMP: build_game.py hashes mx_translate.c
 * and the glslang shim). The disk cache keeps one file per key under <game>/cache/cvk_spirv: the MxOut the translation
 * gave (what the stage uses) and the SPIR-V words; a stage that cannot be translated or compiled is kept too (no words),
 * so it is not tried again at every start. CVK_SHADER_CACHE=0 ignores the cache; CVK_DUMP_GLSL=<dir> writes the GLSL of
 * each stage that fails.
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "cvk_sh.h"
#include "os_file.h"                /* os_dir_create: _mkdir no PE, mkdir no Linux */
#include "gfx_options.h"

#ifndef CVK_MX_STAMP
#define CVK_MX_STAMP 0ull           /* built outside build_game.py: the cache still works, without the translator check */
#endif
#define CVK_SH_BUCKETS 4096
#define CVK_SH_MAGIC 0x53484b43u    /* "CKHS" */

int wt_glsl_to_spirv(int stage, const char *src, uint32_t **words, size_t *count, char *log, size_t log_size);
void wt_spirv_free(uint32_t *words);

typedef struct { uint32_t magic, mxout_size, nwords, pad; uint64_t key; } CacheHeader;

static CvkShader *g_bucket[CVK_SH_BUCKETS];
static pthread_mutex_t g_sh_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_sh_done = PTHREAD_COND_INITIALIZER;
static char g_dir[600];
static int g_cache_on = -1;
static long g_per_stage[6], g_variants;
static long g_made, g_cached, g_failed_tr, g_failed_spv, g_failed_vk, g_written;
static double g_ms_tr, g_ms_spv;

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

void cvk_shader_input(MxIn *in, const CvkStage *st, const uint8_t *code, const uint8_t *cdata) {
    int s = in->stage;
    in->code = code;
    in->code_len = (int)st->code_size;
    in->cdata = cdata;
    in->cdata_size = cdata ? st->cdata_size : 0;
    in->target = 1;
    in->binding_base = CVK_SH_STRIDE * (unsigned)s;
    in->ssbo_base = CVK_SH_STRIDE * (unsigned)s + CVK_SH_SSBO;
    in->tex_base = CVK_SH_STRIDE * (unsigned)s;
    in->image_base = CVK_SH_STRIDE * (unsigned)s + CVK_SH_IMAGE;
    in->lone_lane = s == MX_TESS_CONTROL || s == MX_TESS_EVAL;     /* of the old engine: every GPU */
    in->screen_scale = s == MX_FRAGMENT && cvk_scale_active();      /* game pixels in a scaled pass (cvk_scale.c) */
    memcpy(in->local_size, st->local, sizeof in->local_size);
    in->smem_bytes = st->smem;
    in->lmem_bytes = st->lmem;
    in->tess_prim = st->tess[0];
    in->tess_spacing = st->tess[1];
    in->tess_point = st->tess[2];
    in->tess_order = st->tess[3];
}

static uint64_t fnv(uint64_t h, const void *p, size_t n) {
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

uint64_t cvk_shader_key(const MxIn *in) {
    uint64_t stamp = CVK_MX_STAMP, sizes[2] = {sizeof(MxIn), sizeof(MxOut)};
    uint64_t h = fnv(0xcbf29ce484222325ull, &stamp, sizeof stamp);
    h = fnv(h, sizes, sizeof sizes);
    MxIn k = *in;                   /* the inputs without their pointers: the bytes they point at are hashed instead */
    k.code = NULL;
    k.cdata = NULL;
    h = fnv(h, &k, sizeof k);
    h = fnv(h, in->code, (size_t)in->code_len);
    if (in->cdata) h = fnv(h, in->cdata, in->cdata_size);
    return h;
}

CvkShader *cvk_shader_get(uint64_t key, int stage, int *mine) {
    pthread_mutex_lock(&g_sh_lock);
    CvkShader **b = &g_bucket[key % CVK_SH_BUCKETS], *sh = *b;
    while (sh && sh->key != key) sh = sh->next;
    *mine = 0;
    if (!sh && (sh = calloc(1, sizeof *sh)) != NULL) {
        sh->key = key;
        sh->stage = stage;
        sh->state = CVK_SH_BUILDING;
        sh->next = *b;
        *b = sh;
        *mine = 1;
    }
    pthread_mutex_unlock(&g_sh_lock);
    return sh;
}

void cvk_shader_wait(CvkShader *sh) {
    pthread_mutex_lock(&g_sh_lock);
    while (sh->state == CVK_SH_BUILDING) pthread_cond_wait(&g_sh_done, &g_sh_lock);
    pthread_mutex_unlock(&g_sh_lock);
}

static void finish(CvkShader *sh, int state) {
    pthread_mutex_lock(&g_sh_lock);
    sh->state = state;
    pthread_cond_broadcast(&g_sh_done);
    pthread_mutex_unlock(&g_sh_lock);
}

static int cache_dir(void) {
    int on = __atomic_load_n(&g_cache_on, __ATOMIC_ACQUIRE);
    if (on >= 0) return on;
    pthread_mutex_lock(&g_sh_lock);
    on = __atomic_load_n(&g_cache_on, __ATOMIC_RELAXED);
    if (on >= 0) {
        pthread_mutex_unlock(&g_sh_lock);
        return on;
    }
    const char *e = getenv("CVK_SHADER_CACHE");
    on = !(e && e[0] == '0');
    char base[512];
    snprintf(base, sizeof base, "%s", gfx_options()->path);       /* <game>/config/graphics.ini -> <game>/cache */
    for (int k = 0; k < 2; k++) {
        char *s = strrchr(base, '/'), *s2 = strrchr(base, '\\');
        if (s2 > s) s = s2;
        if (s) *s = 0;
    }
    char top[560];
    snprintf(top, sizeof top, "%s/cache", base);
    snprintf(g_dir, sizeof g_dir, "%s/cvk_spirv", top);
    os_dir_create(top);
    os_dir_create(g_dir);
    if (on) LOG_I("CVK", "shader cache: %s", g_dir);
    __atomic_store_n(&g_cache_on, on, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_sh_lock);
    return on;
}

uint64_t cvk_shader_stamp(void) {
    return (uint64_t)CVK_MX_STAMP;
}

const char *cvk_shader_cache_dir(void) {
    return cache_dir() ? g_dir : NULL;
}

static void cache_path(char *out, size_t n, uint64_t key) {
    snprintf(out, n, "%s/%016llx.spv", g_dir, (unsigned long long)key);
}

/* 1: sh->meta and *words / *nwords from the cache (nwords 0: the stage failed when it was made) */
static int cache_load(CvkShader *sh, uint32_t **words, uint32_t *nwords) {
    char path[640];
    if (!cache_dir()) return 0;
    cache_path(path, sizeof path, sh->key);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    CacheHeader h;
    int ok = fread(&h, sizeof h, 1, f) == 1 && h.magic == CVK_SH_MAGIC && h.key == sh->key &&
             h.mxout_size == sizeof(MxOut) && h.nwords < (64u << 20) && fread(&sh->meta, sizeof(MxOut), 1, f) == 1;
    *words = NULL;
    *nwords = 0;
    if (ok && h.nwords) {
        *words = malloc((size_t)h.nwords * 4);
        ok = *words && fread(*words, 4, h.nwords, f) == h.nwords;
        if (!ok) {
            free(*words);
            *words = NULL;
        }
    }
    fclose(f);
    sh->meta.glsl = NULL;
    if (ok) *nwords = h.nwords;
    return ok;
}

/* written to a temporary name and renamed: a reader never sees half a file */
static void cache_store(const CvkShader *sh, const uint32_t *words, uint32_t nwords) {
    char path[640], tmp[700];
    if (!cache_dir()) return;
    cache_path(path, sizeof path, sh->key);
    snprintf(tmp, sizeof tmp, "%s.%lx.tmp", path, (unsigned long)pthread_self());
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    CacheHeader h = {CVK_SH_MAGIC, (uint32_t)sizeof(MxOut), nwords, 0, sh->key};
    MxOut m = sh->meta;
    m.glsl = NULL;
    int ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(&m, sizeof m, 1, f) == 1 &&
             (!nwords || fwrite(words, 4, nwords, f) == nwords);
    ok = fclose(f) == 0 && ok;
    if (ok && rename(tmp, path) == 0) {
        __atomic_fetch_add(&g_written, 1, __ATOMIC_RELAXED);
    } else {
        remove(tmp);
    }
}

static void dump_glsl(const CvkShader *sh, const char *glsl) {
    const char *dir = getenv("CVK_DUMP_GLSL");
    if (!dir || !dir[0] || !glsl) return;
    char path[600];
    snprintf(path, sizeof path, "%s/%016llx_s%d.glsl", dir, (unsigned long long)sh->key, sh->stage);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fputs(glsl, f);
    fclose(f);
}

/* 1 and the words, or 0 (the reason is logged for the first stages that fail) */
static int translate(CvkShader *sh, const MxIn *in, uint32_t **words, uint32_t *nwords) {
    MxOut out;
    memset(&out, 0, sizeof out);
    double t0 = now_ms();
    int ok = mx_translate(in, &out);
    double t1 = now_ms();
    sh->meta = out;
    sh->meta.glsl = NULL;
    __atomic_fetch_add(&g_made, 1, __ATOMIC_RELAXED);
    if (!ok || !out.glsl) {
        if (__atomic_fetch_add(&g_failed_tr, 1, __ATOMIC_RELAXED) < 16)
            LOG_W("CVK", "stage %d %016llx: not translated (%s): %s", sh->stage, (unsigned long long)sh->key, out.op, out.why);
        free(out.glsl);
        return 0;
    }
    char log[1024];
    size_t count = 0;
    uint32_t *w = NULL;
    ok = wt_glsl_to_spirv(in->stage, out.glsl, &w, &count, log, sizeof log);
    double t2 = now_ms();
    g_ms_tr += t1 - t0;                 /* shortcut: unlocked sums of doubles, a report figure only */
    g_ms_spv += t2 - t1;
    if (!ok) {
        if (__atomic_fetch_add(&g_failed_spv, 1, __ATOMIC_RELAXED) < 16) {
            char *nl = strchr(log, '\n');
            if (nl && strchr(nl + 1, '\n')) *strchr(nl + 1, '\n') = 0;      /* the first two lines */
            LOG_W("CVK", "stage %d %016llx: GLSL not compiled: %s", sh->stage, (unsigned long long)sh->key, log);
        }
        dump_glsl(sh, out.glsl);
        free(out.glsl);
        return 0;
    }
    free(out.glsl);
    *words = malloc(count * 4);
    if (*words) memcpy(*words, w, count * 4);
    wt_spirv_free(w);
    *nwords = *words ? (uint32_t)count : 0;
    return *words != NULL;
}

/* the fragment stage's sets 0 and 1 become 2 and 3 (cvk_sh.h): every OpDecorate <id> DescriptorSet <n> gets n + 2.
 * Done on the words given to the driver, so the disk cache keeps the translator's words. */
static void fragment_sets(uint32_t *words, uint32_t nwords) {
    enum { OP_DECORATE = 71, DECORATION_DESCRIPTOR_SET = 34, SPIRV_HEADER = 5 };
    for (uint32_t i = SPIRV_HEADER; i < nwords;) {
        uint32_t op = words[i] & 0xffffu, len = words[i] >> 16;
        if (len == 0 || i + len > nwords) return;            /* not well formed: leave the rest as it is */
        if (op == OP_DECORATE && len >= 4 && words[i + 2] == DECORATION_DESCRIPTOR_SET) words[i + 3] += 2;
        i += len;
    }
}

void cvk_shader_build(CvkShader *sh, const MxIn *in) {
    uint32_t *words = NULL, nwords = 0;
    int from_cache = cache_load(sh, &words, &nwords);
    if (from_cache) {
        __atomic_fetch_add(&g_cached, 1, __ATOMIC_RELAXED);
    } else {
        translate(sh, in, &words, &nwords);
        cache_store(sh, words, nwords);
    }
    if (!nwords) {
        finish(sh, CVK_SH_FAILED);
        return;
    }
    if (sh->stage == MX_FRAGMENT) fragment_sets(words, nwords);
    VkShaderModuleCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = (size_t)nwords * 4,
                                   .pCode = words};
    VkResult r = vkCreateShaderModule(g_cvk.dev, &ci, NULL, &sh->module);
    if (sh->stage >= 0 && sh->stage < 6) __atomic_fetch_add(&g_per_stage[sh->stage], 1, __ATOMIC_RELAXED);
    free(words);
    if (r != VK_SUCCESS) {
        if (__atomic_fetch_add(&g_failed_vk, 1, __ATOMIC_RELAXED) < 4) LOG_W("CVK", "vkCreateShaderModule: %d", (int)r);
        finish(sh, CVK_SH_FAILED);
        return;
    }
    finish(sh, CVK_SH_READY);
}

void cvk_shader_report(FILE *out) {
    fprintf(out, "cvk: shaders: %ld translated (%.0f ms translating, %.0f ms compiling), %ld from the cache, %ld written; "
                 "failed: %ld translation, %ld GLSL, %ld module\n",
            g_made, g_ms_tr, g_ms_spv, g_cached, g_written, g_failed_tr, g_failed_spv, g_failed_vk);
    fprintf(out, "cvk: shader variants made for draws: %ld\n", g_variants);
    cvk_varcache_report(out);
    fprintf(out, "cvk: modules per stage: vertex %ld, fragment %ld, geometry %ld, tess control %ld, tess eval %ld, compute %ld\n",
            g_per_stage[0], g_per_stage[1], g_per_stage[2], g_per_stage[3], g_per_stage[4], g_per_stage[5]);
}

/* A variant of a program's stage for one draw: integer vertex attributes, integer textures, the outputs the paired
 * fragment stage reads (MxIn.force_out). Made on the submitting thread the first time (from the disk cache when it has
 * it); the code is read from the game's shader memory, which stays while the program is in use. */
CvkShader *cvk_shader_variant(const CvkProgram *p, int s, uint32_t int_attrs, uint32_t sint_attrs, uint32_t int_tex,
                              uint32_t sint_tex, uint32_t force_out) {
    const CvkStage *st = &p->st[s];
    if (!st->valid) return NULL;
    const CvkShader *base = p->sh[s];
    static struct {
        const CvkShader *base;
        uint32_t int_attrs, sint_attrs, int_tex, sint_tex, force_out;
        int stage;
        CvkShader *sh;
    } vcache[2048];
    uint64_t vh = (uint64_t)(uintptr_t)base ^ ((uint64_t)int_attrs * 0x9e3779b97f4a7c15ull) ^
                  ((uint64_t)sint_attrs * 0xbf58476d1ce4e5b9ull) ^ ((uint64_t)int_tex * 0x94d049bb133111ebull) ^
                  ((uint64_t)sint_tex * 0x517cc1b727220a95ull) ^ ((uint64_t)force_out * 0x2545f4914f6cdd1dull) ^
                  (uint64_t)s;
    size_t vi = (size_t)((vh ^ (vh >> 32)) & 2047u);
    if (base && vcache[vi].base == base && vcache[vi].stage == s && vcache[vi].int_attrs == int_attrs &&
        vcache[vi].sint_attrs == sint_attrs && vcache[vi].int_tex == int_tex && vcache[vi].sint_tex == sint_tex &&
        vcache[vi].force_out == force_out) {
        return vcache[vi].sh;
    }
    MxIn in;
    memset(&in, 0, sizeof in);                   /* the key hashes the struct: its padding must be zero */
    in.stage = s;
    cvk_shader_input(&in, st, (const uint8_t *)(uintptr_t)st->code, st->cdata ? (const uint8_t *)(uintptr_t)st->cdata : NULL);
    in.int_attrs = int_attrs;
    in.sint_attrs = sint_attrs;
    in.int_tex = int_tex;
    in.sint_tex = sint_tex;
    in.force_out = force_out;
    int mine = 0;
    CvkShader *sh = cvk_shader_get(cvk_shader_key(&in), s, &mine);
    if (!sh) return NULL;
    double t0 = cvk_now_ms();
    if (mine) {
        cvk_shader_build(sh, &in);
        __atomic_fetch_add(&g_variants, 1, __ATOMIC_RELAXED);
        if (base && sh->state == CVK_SH_READY) {
            cvk_varcache_record(base->key, s, int_attrs, sint_attrs, int_tex, sint_tex, force_out);
        }
    } else {
        cvk_shader_wait(sh);
    }
    cvk_stall_add(CVK_STALL_VARIANT, cvk_now_ms() - t0);
    if (base && sh->state == CVK_SH_READY) {
        vcache[vi].base = base;
        vcache[vi].int_attrs = int_attrs;
        vcache[vi].sint_attrs = sint_attrs;
        vcache[vi].int_tex = int_tex;
        vcache[vi].sint_tex = sint_tex;
        vcache[vi].force_out = force_out;
        vcache[vi].stage = s;
        vcache[vi].sh = sh;
    }
    return sh;
}
