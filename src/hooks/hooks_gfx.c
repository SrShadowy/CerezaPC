/* CerezaPC: Graphics, Level-of-Detail, Resolution and Camera Hooks (Linux First) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "hooks_common.h"
#include "hooks_gfx.h"
#include "hooks_ui.h"

DLLEXPORT volatile int game_model_lod;
DLLEXPORT volatile int game_fsr_w;
DLLEXPORT volatile int game_fsr_h;
DLLEXPORT volatile int game_fsr_phases;
DLLEXPORT GameMvPair game_mv_pairs[1 << 16];

void h_model_lod(Ctx *c) {
    int32_t last, *out = (int32_t *)(uintptr_t)c->x[1];
    last = (int32_t)rd32(c->x[0] + 0x14);
    int levels = ((int32_t)c->x[2] < last) ? (int32_t)c->x[2] : last;
    f_7100bd563c(c);
    if (!game_model_lod) {
        const char *e = getenv("WT_MODEL_LOD");
        game_model_lod = (e && !strcmp(e, "highest")) ? 2 : 1;
    }
    if (game_model_lod == 2 && (*out > 0 || (*out == -1 && levels > 0))) {
        *out = 0;
    }
}

void h_res_select(Ctx *c) {
    static int hold = -1;
    if (hold < 0) {
        const char *e = getenv("WT_RES_HOLD");
        hold = (!e || atoi(e));
    }
    uint64_t g = rd64(0x710249c4a8ull);
    if (!hold || !g) {
        f_71006d3bb4(c);
        return;
    }
    int32_t *n = (int32_t *)(uintptr_t)(g + 0x4a34);
    int32_t was = *n;
    *n = -8;
    f_71006d3bb4(c);
    *n = was;
}

void h_gfx_setup(Ctx *c) {
    float a = hooks_aspect_want();
    if (a > 16.0f / 9.0f) {
        uint64_t sz = rd64(c->x[0] + 0x90);
        uint64_t extra = ((uint64_t)((double)sz * (a * 9.0 / 16.0 - 1.0)) + 0x1fffff) & ~0x1fffffull;
        sz += extra;
        wr64(c->x[0] + 0x90, sz);
        printf("aspect: render-target heap is 0x%llx bytes\n", (unsigned long long)sz);
    }
    f_7100d01380(c);
}

static inline float vert_plus(float fov, float a) {
    return 2.0f * atanf(tanf(fov * 0.5f) * (16.0f / 9.0f) / a);
}

void h_camera_perspective(Ctx *c) {
    float a = hooks_aspect_want();
    int32_t w = (int32_t)c->x[1], h = (int32_t)c->x[2];
    float d = (h > 0) ? ((float)w / (float)h - 16.0f / 9.0f) : 1.0f;
    if (a > 0.0f && d < 0.018f && d > -0.018f) {
        c->x[1] = (uint32_t)(int32_t)((float)h * a + 0.5f);
        if (a < 16.0f / 9.0f) {
            c->v[0].f[0] = vert_plus(c->v[0].f[0], a);
        }
    }
    f_7100cba90c(c);
}

void h_camera_fov(Ctx *c) {
    float a = hooks_aspect_want();
    uint64_t cam = rd64(c->x[0]);
    float ca = *(float *)(uintptr_t)(cam + 0x3d8);
    if (a > 0.0f && a < 16.0f / 9.0f && ca == ca && ca - a < 0.001f && a - ca < 0.001f) {
        c->v[0].f[0] = vert_plus(c->v[0].f[0], a);
    }
    f_7100cba97c(c);
}

static float halton(int i, int b) {
    float f = 1.0f, r = 0.0f;
    for (; i > 0; i /= b) {
        f /= (float)b;
        r += f * (float)(i % b);
    }
    return r;
}

void h_cam_upload(Ctx *c) {
    int w = game_fsr_w, h = game_fsr_h;
    uint64_t rec = c->x[0], pool = 0, recs = 0, mgr = 0;
    uint32_t idx = 0, one = 1, ext = 0;
    if (w > 0 && h > 0) {
        pool = rd64(0x71024ac350ull);
        mgr = rd64(0x710249d0d8ull);
    }
    if (pool && mgr) {
        recs = rd64(pool);
        idx = rd32(mgr + 0x16d0);
    }
    static uint64_t jrec;
    if (!recs || rec != recs + (uint64_t)idx * 0x410) {
        if (rec == jrec) {
            wr32(rec + 0x3f0, one);
            jrec = 0;
        }
        f_7100cb9440(c);
        return;
    }
    jrec = rec;
    static uint32_t n;
    int k = (int)(n++ % (uint32_t)(game_fsr_phases > 0 ? game_fsr_phases : 8)) + 1;
    float jx = 2.0f * (halton(k, 2) - 0.5f) / (float)w;
    float jy = -2.0f * (halton(k, 3) - 0.5f) / (float)h;
    float m[32], j[32];
    memcpy(m, (const void *)(uintptr_t)(rec + 0x40), sizeof(m));
    memcpy(j, m, sizeof(j));
    for (int a = 0; a < 32; a += 4) {
        j[a] += jx * j[a + 3];
        j[a + 1] += jy * j[a + 3];
    }
    ext = rd32(rec + 0x400);
    memcpy((void *)(uintptr_t)(rec + 0x40), j, sizeof(j));
    wr32(rec + 0x3f0, one);
    f_7100cb9440(c);
    memcpy((void *)(uintptr_t)(rec + 0x40), m, sizeof(m));
    if (ext) {
        memcpy((void *)(uintptr_t)(rec + 0x1b0), m, sizeof(m));
    }
}

static uint32_t mv_hash(uint64_t a, uint64_t b) {
    uint64_t h = (a ^ (b << 1) ^ (b >> 7)) * 0x9e3779b97f4a7c15ull;
    return (uint32_t)(h >> 48);
}

void h_palette_upload(Ctx *c) {
    uint64_t obj = c->x[0], tab = c->x[1], part = c->x[2];
    uint64_t buf = 0, base = 0, stride = 0;
    int32_t ent = 0;
    uint32_t alt = 0, idx = 0;
    if (game_fsr_w > 0) {
        ent = (int32_t)rd32(obj + 0x88);
        buf = rd64(tab + (uint64_t)((int64_t)ent * 0x18));
    }
    if (buf) {
        alt = rd32(buf + 0x18);
        idx = rd32(buf + (alt ? 0x6c : 0x68));
        base = rd64(buf + 0x30);
        stride = rd64(buf + 0x38);
    }
    f_7100d17d44(c);
    if (!buf || (uint32_t)c->x[0] != 1 || !base) return;

    static struct { uint64_t obj, part, dst; } last[1 << 16];
    static char lock;
    uint64_t dst = base + stride * (uint64_t)(int64_t)(int32_t)idx;
    uint64_t prev = 0;

    while (__atomic_exchange_n(&lock, 1, __ATOMIC_ACQUIRE)) {}
    {
        uint32_t h = mv_hash(obj, part);
        if (last[h].obj == obj && last[h].part == part) prev = last[h].dst;
        last[h].obj = obj;
        last[h].part = part;
        last[h].dst = dst;
        GameMvPair *p = &game_mv_pairs[mv_hash(dst, 0)];
        p->dst = 0;
        p->prev = prev;
        p->dst = dst;
    }
    __atomic_store_n(&lock, 0, __ATOMIC_RELEASE);
}
