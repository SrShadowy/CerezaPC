/* CerezaPC: Frame Timing, Decoupled Clock and Cutscene FPS Hooks (Linux First) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "hooks_common.h"
#include "hooks_timing.h"
#include "hooks_debug.h"
#include "scene_step.h"

#define GUEST_STATE_FLAGS 0x710249c388ull
#define GUEST_SCENE_SLOTS 0x71024aae68ull
#define GUEST_CLOCK_OVERRIDE 0x71024aaea0ull

DLLEXPORT volatile int game_cutscene_fps;

static int g_fps_forced;
static int g_one_pass;
static int g_half;
static int g_exact;

static volatile uint64_t g_upd;
static float fc_stab[256];
static uint64_t fc_gtab[256];

static int uncap_on(void) {
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("RECOMPS_UNCAP");
        v = (e && atoi(e));
    }
    return v;
}

static uint32_t state_flags(void) {
    uint64_t fp = rd64(GUEST_STATE_FLAGS);
    return rd32(fp);
}

static int scene_playing(uint32_t ev) {
    uint64_t slots = rd64(GUEST_SCENE_SLOTS);
    for (int i = 0; slots && i < 8; i++) {
        uint64_t q = slots + 112 * (uint64_t)i;
        uint32_t on = rd32(q);
        uint64_t sc = rd64(q + 56);
        if (!(on & 1) || !sc) continue;
        uint64_t hdr = rd64(sc + 8);
        if (!hdr) continue;
        uint32_t n = rd32(hdr + 4);
        if (n == ev) return 1;
    }
    return 0;
}

B3_FN void f_71007077d0(Ctx *c);
static void keep_movie_flag(Ctx *c) {
    static uint64_t told;
    uint64_t slots = rd64(GUEST_SCENE_SLOTS);
    uint64_t x0 = c->x[0];
    for (int i = 0; slots && i < 8; i++) {
        uint64_t q = slots + 112 * (uint64_t)i;
        uint32_t on = rd32(q);
        uint64_t sc = rd64(q + 56);
        if (!(on & 1) || !sc) continue;
        uint32_t movie = rd32(sc + 168);
        uint64_t hdr = rd64(sc + 8);
        int8_t fps = (int8_t)rd8(hdr + 144);
        int8_t base = (int8_t)rd8(hdr + 145);
        uint32_t flags = state_flags();
        if (!movie_flag_lost(flags, movie != 0, fps, base)) continue;
        c->x[0] = 1;
        f_71007077d0(c);
        c->x[0] = x0;
        if (sc != told) {
            told = sc;
            printf("movie scene %d: flag 28 restored\n", i);
            fflush(stdout);
        }
        return;
    }
}

void h_fps_mode_set(Ctx *c) {
    static int last = -1;
    if (!game_cutscene_fps) {
        const char *e = getenv("WT_CUTSCENE_FPS");
        game_cutscene_fps = (e && atoi(e) == 60) ? 60 : 30;
    }
    int sixty = (game_cutscene_fps == 60);
    int want = (int)(uint32_t)c->x[0];
    if (want != last) {
        struct timespec ts;
        timespec_get(&ts, TIME_UTC);
        printf("fps mode: requested %d (%s) at %.3f s%s\n",
               want, want == 0 ? "60 fps" : want == 1 ? "30 fps" : want == 2 ? "15 fps" : "?",
               (double)ts.tv_sec + (double)ts.tv_nsec / 1e9,
               sixty && want == 1 ? " (forced 60)" : "");
        fflush(stdout);
        last = want;
    }
    g_fps_forced = (want == 1 && (g_exact ? !uncap_on() : (uncap_on() || sixty || (state_flags() & 0x10000))));
    if (g_fps_forced) c->x[0] = 0;
    f_7100d02de0(c);
}

void h_main_pass(Ctx *c) {
    int first = (c->x[30] == 0x7100670d8cull);
    f_7100b20a20(c);
    if (!first || !g_one_pass) return;
    if (state_flags() & 0x200000) g_half = 0;
    else c->x[21] &= ~(uint64_t)0x10000000;
}

void h_step_kind(Ctx *c) {
    if (scene_second(&g_half, g_one_pass)) {
        uint32_t f = state_flags() & ~0x8000000u;
        wr32(c->x[19], f);
    }
    f_710067037c(c);
}

void h_frame_clock(Ctx *c) {
    uint64_t obj = c->x[0];
    keep_movie_flag(c);
    test_witch_time(c);

    int fixed = ((uint32_t)c->x[1] == 0);
    int ride = (state_flags() & 0x10000);
    g_exact = (fixed && ride && scene_playing(0xa142));
    g_one_pass = (fixed && c->v[0].f[0] == 1.0f && (game_cutscene_fps == 60 || uncap_on() || ride));

    f_7100c1f600(c);

    static float owed;
    static int was_fixed;
    if (fixed) {
        float v = *(float *)(uintptr_t)(obj + 0xe0);
        float ms = *(float *)(uintptr_t)(obj + 0xf0);
        uint32_t flags = state_flags();
        float even = g_one_pass ? 0.5f : 1.0f;
        float due = (ms > 0.0f && ms == ms) ? (ms / (1000.0f / 30.0f)) : even;
        if (uncap_on() && due < even && !g_exact) even = due;
        if (!was_fixed || (flags & 0x4001)) { owed = 0.0f; due = even; }
        float k = g_exact ? scene_even(&owed, due, even, &g_one_pass, g_half) : scene_step(&owed, due, even);
        v *= g_one_pass ? (2.0f * k) : k;
        memcpy((void *)(uintptr_t)(obj + 0xe0), &v, 4);
    }
    was_fixed = fixed;

    if (!fixed && uncap_on()) {
        uint64_t p = rd64(GUEST_CLOCK_OVERRIDE);
        float ov = *(float *)(uintptr_t)p;
        float ms = *(float *)(uintptr_t)(obj + 0xf0);
        float per = *(float *)(uintptr_t)(obj + 0xec);
        if (!(ov > 0.0f) && per > 0.0f && ms == ms) {
            float s = ms / per;
            float z = 0.0f;
            s = (s < 0.0625f) ? 0.0625f : (s > 2.0f ? 2.0f : s);
            memcpy((void *)(uintptr_t)(obj + 0xe0), &s, 4);
            memcpy((void *)(uintptr_t)(obj + 0xe4), &z, 4);
        }
    }

    static double acc;
    static uint64_t g;
    float st = *(float *)(uintptr_t)(obj + 0xe0);
    acc += (st > 0.0f && st == st) ? (double)st : 0.0;
    int t = (int)(acc + 1e-3);
    if (t > 4) { t = 4; acc = 4.0; }
    acc -= t;
    if (acc < 0) acc = 0;
    g += (uint64_t)t;

    fc_gtab[(g_upd + 1) & 255] = g;
    fc_stab[(g_upd + 1) & 255] = (st > 0.0f && st == st) ? st : 1.0f;
    __atomic_store_n(&g_upd, g_upd + 1, __ATOMIC_RELEASE);
}

typedef struct { uint64_t key, field, S, U; int64_t now, carry; float f; } FcCnt;
#define FC_CNTS 4096
static FcCnt fc_cnt[FC_CNTS];

static int fc_sites_on(void) {
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("WT_FPS_COUNTERS");
        v = (uncap_on() && !(e && !atoi(e)));
    }
    return v;
}

static FcCnt *fc_find(uint64_t key, uint64_t field) {
    uint64_t a = (key * 0x9E3779B97F4A7C15ull ^ field);
    a ^= a >> 33; a *= 0xff51afd7ed558ccdull; a ^= a >> 33;
    FcCnt *victim = 0;
    for (int i = 0; i < 8; i++) {
        FcCnt *r = &fc_cnt[(a + (uint64_t)i) % FC_CNTS];
        uint64_t k = __atomic_load_n(&r->key, __ATOMIC_ACQUIRE);
        if (k == key && r->field == field) return r;
        if (!k) {
            if (__atomic_compare_exchange_n(&r->key, &k, key, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                r->field = field; r->U = ~0ull; r->now = r->carry = 0; return r;
            }
            if (k == key && r->field == field) return r;
            continue;
        }
        if (!victim || r->U < victim->U) victim = r;
    }
    victim->key = key; victim->field = field; victim->U = ~0ull; victim->now = victim->carry = 0;
    return victim;
}

static int64_t fc_visit(uint64_t key, uint64_t field, FcCnt **rp) {
    uint64_t n = __atomic_load_n(&g_upd, __ATOMIC_ACQUIRE);
    uint64_t g = fc_gtab[n & 255];
    FcCnt *r = fc_find(key, field);
    int64_t de;
    if (r->U == n) {
        de = r->now;
    } else {
        if (r->U == n - 1) {
            de = (int64_t)(g - r->S);
            if (de < 0) de = 0;
            if (de > 4) de = 4;
            de += r->carry;
        } else {
            de = 1;
        }
        r->carry = 0;
        if (de > 8) { r->carry = de - 8; de = 8; }
        r->now = de;
    }
    r->S = g; r->U = n;
    *rp = r;
    return de;
}

static void fc_limit(FcCnt *r, int64_t *de, int64_t keep) {
    if (*de > keep) {
        r->carry += *de - keep;
        if (r->carry > 8) r->carry = 8;
        *de = keep;
    }
}

uint32_t fps_ci(Ctx *c, uint64_t key, uint64_t field, uint32_t wb, int k, int sign) {
    (void)c;
    if (!fc_sites_on() || !g_upd) return (uint32_t)k;
    FcCnt *r;
    int64_t de = fc_visit(key, field, &r), w = (int32_t)wb;
    if (sign < 0 && w == 0) { r->carry = 0; return (uint32_t)k; }
    if (sign < 0) fc_limit(r, &de, w > k ? 1 + (w - k) / k : 1);
    else fc_limit(r, &de, 1);
    return (uint32_t)(k * de);
}

int fps_cf(Ctx *c, uint64_t key, uint64_t field, float w, int sign) {
    (void)c;
    if (!fc_sites_on() || !g_upd) return 1;
    FcCnt *r;
    int64_t de = fc_visit(key, field, &r);
    fc_limit(r, &de, sign < 0 ? (w >= 2.0f ? 1 + (int64_t)(w - 1.0f) : 1) : 1);
    return (int)de;
}

float fps_fs(Ctx *c, uint64_t key, uint64_t field) {
    (void)c;
    if (!fc_sites_on() || !g_upd) return 1.0f;
    uint64_t n = __atomic_load_n(&g_upd, __ATOMIC_ACQUIRE);
    FcCnt *r = fc_find(key, field);
    float f = (r->U == n) ? r->f : (r->U == n - 1 ? fc_stab[n & 255] : 1.0f);
    r->f = f; r->U = n; r->S = fc_gtab[n & 255];
    return f;
}

void fps_ease(Ctx *c, int r) {
    float k = c->v[r].f[0];
    float st = fc_stab[__atomic_load_n(&g_upd, __ATOMIC_ACQUIRE) & 255];
    if (fc_sites_on() && st != 1.0f && k > 0.0f && k < 1.0f) {
        c->v[r].f[0] = 1.0f - powf(1.0f - k, st);
    }
}

void fps_ease_map(Ctx *c, int r) {
    static uint64_t map_upd = ~(uint64_t)0 - 1;
    uint64_t n = __atomic_load_n(&g_upd, __ATOMIC_ACQUIRE);
    if (r < 0) map_upd = n;
    else if (n - map_upd <= 1) fps_ease(c, r);
}
