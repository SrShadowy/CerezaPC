/*
 * CerezaPC cvk — persistent index of draw-time shader variants for GPL pre-warming (cvk_shq.c -> cvk_gpl.c).
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * Variants depend on draw state (integer vertex attributes, integer textures, extra fragment inputs) that is not known
 * when nvnProgramSetShaders runs. Recording each distinct (base_key -> variant flags) once to variants.bin lets later
 * runs load the cached SPIR-V and queue its GPL library during shader preparation before any draw reaches it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cvk_sh.h"

#define CVK_VAR_MAGIC 0x56415243u   /* "VARC" */
#define CVK_VAR_VER 1u
#define CVK_VAR_BUCKETS 2048
#define CVK_VAR_FILE "variants.bin"

typedef struct {
    uint32_t magic, ver;
    uint64_t stamp;
} VarHeader;

typedef struct {
    uint64_t base_key;
    uint32_t stage, int_attrs, sint_attrs, int_tex, sint_tex, force_out;
} VarKey;

typedef struct VarNode {
    VarKey k;
    struct VarNode *next;
} VarNode;

static VarNode *g_buckets[CVK_VAR_BUCKETS];
static pthread_mutex_t g_vc_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_vc_loaded;             /* 0 unloaded, 1 ready, -1 disabled */
static char g_vc_path[640];
static long g_vc_loaded_n, g_vc_saved_n, g_vc_prewarmed;

static int vc_insert_locked(const VarKey *k) {
    VarNode **b = &g_buckets[k->base_key % CVK_VAR_BUCKETS];
    for (VarNode *n = *b; n; n = n->next) {
        if (memcmp(&n->k, k, sizeof *k) == 0) return 0;
    }
    VarNode *n = malloc(sizeof *n);
    if (!n) return 0;
    n->k = *k;
    n->next = *b;
    *b = n;
    return 1;
}

static void vc_ensure_loaded(const char *dir) {
    if (g_vc_loaded) return;
    if (!dir || !dir[0]) {
        g_vc_loaded = -1;
        return;
    }
    snprintf(g_vc_path, sizeof g_vc_path, "%s/%s", dir, CVK_VAR_FILE);
    g_vc_loaded = 1;
    FILE *f = fopen(g_vc_path, "rb");
    if (!f) return;
    VarHeader h;
    if (fread(&h, sizeof h, 1, f) != 1 || h.magic != CVK_VAR_MAGIC || h.ver != CVK_VAR_VER ||
        h.stamp != cvk_shader_stamp()) {
        fclose(f);
        remove(g_vc_path);
        return;
    }
    VarKey k;
    while (fread(&k, sizeof k, 1, f) == 1) {
        if (vc_insert_locked(&k)) g_vc_loaded_n++;
    }
    fclose(f);
    if (g_vc_loaded_n) LOG_I("CVK", "variant cache: %ld entries loaded", g_vc_loaded_n);
}

static void vc_append_file(const VarKey *k) {
    FILE *f = fopen(g_vc_path, "r+b");
    int write_hdr = 0;
    if (!f) {
        f = fopen(g_vc_path, "wb");
        write_hdr = 1;
    } else if (fseek(f, 0, SEEK_END) != 0 || ftell(f) < (long)sizeof(VarHeader)) {
        fclose(f);
        f = fopen(g_vc_path, "wb");
        write_hdr = 1;
    }
    if (!f) return;
    if (write_hdr) {
        VarHeader h = {CVK_VAR_MAGIC, CVK_VAR_VER, cvk_shader_stamp()};
        fwrite(&h, sizeof h, 1, f);
    }
    fwrite(k, sizeof *k, 1, f);
    fclose(f);
}

void cvk_varcache_record(uint64_t base_key, int stage, uint32_t int_attrs, uint32_t sint_attrs, uint32_t int_tex,
                         uint32_t sint_tex, uint32_t force_out) {
    if (!base_key) return;
    const char *dir = cvk_shader_cache_dir();
    VarKey k;
    memset(&k, 0, sizeof k);
    k.base_key = base_key;
    k.stage = (uint32_t)stage;
    k.int_attrs = int_attrs;
    k.sint_attrs = sint_attrs;
    k.int_tex = int_tex;
    k.sint_tex = sint_tex;
    k.force_out = force_out;
    pthread_mutex_lock(&g_vc_lock);
    vc_ensure_loaded(dir);
    if (g_vc_loaded > 0 && vc_insert_locked(&k)) {
        vc_append_file(&k);
        g_vc_saved_n++;
    }
    pthread_mutex_unlock(&g_vc_lock);
}

void cvk_varcache_prewarm(uint64_t base_key, int stage, const CvkStage *st, const uint8_t *code, const uint8_t *cdata) {
    if (!base_key || !st || !st->valid || !code) return;
    const char *dir = cvk_shader_cache_dir();
    VarKey list[32];
    int n = 0;
    pthread_mutex_lock(&g_vc_lock);
    vc_ensure_loaded(dir);
    if (g_vc_loaded > 0) {
        for (VarNode *node = g_buckets[base_key % CVK_VAR_BUCKETS]; node && n < 32; node = node->next) {
            if (node->k.base_key == base_key && node->k.stage == (uint32_t)stage) list[n++] = node->k;
        }
    }
    pthread_mutex_unlock(&g_vc_lock);

    for (int i = 0; i < n; i++) {
        MxIn in;
        memset(&in, 0, sizeof in);
        in.stage = stage;
        cvk_shader_input(&in, st, code, cdata);
        in.int_attrs = list[i].int_attrs;
        in.sint_attrs = list[i].sint_attrs;
        in.int_tex = list[i].int_tex;
        in.sint_tex = list[i].sint_tex;
        in.force_out = list[i].force_out;
        int mine = 0;
        CvkShader *sh = cvk_shader_get(cvk_shader_key(&in), stage, &mine);
        if (!sh) continue;
        if (mine) cvk_shader_build(sh, &in);
        else cvk_shader_wait(sh);
        if (sh->state == CVK_SH_READY) {
            cvk_gpl_prewarm(sh);
            __atomic_fetch_add(&g_vc_prewarmed, 1, __ATOMIC_RELAXED);
        }
    }
}

void cvk_varcache_report(FILE *out) {
    fprintf(out, "cvk: variant cache: %ld loaded, %ld new recorded, %ld pre-warmed\n",
            g_vc_loaded_n, g_vc_saved_n, g_vc_prewarmed);
}
