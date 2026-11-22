/* CerezaPC: Geometric Acceleration and Spatial Partitioning Hooks (Linux First) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "hooks_common.h"
#include "hooks_geo.h"
#include "quad_walk.h"

static uint32_t even_bits16(uint32_t v) {
    v &= 0x55555555u;
    v = (v | v >> 1) & 0x33333333u;
    v = (v | v >> 2) & 0x0F0F0F0Fu;
    v = (v | v >> 4) & 0x00FF00FFu;
    return (v | v >> 8) & 0x0000FFFFu;
}

static void morton_split32(Ctx *c) {
    uint64_t a = c->x[1], b = c->x[2];
    uint32_t v = (uint32_t)c->x[0];
    uint32_t e = even_bits16(v);
    uint32_t o = even_bits16(v >> 1);
    wr32(a, e);
    wr32(b, o);
    c->x[0] = o;
    c->x[8] = 32;
    c->x[9] = 0x80000000u;
}

static void morton_check(Ctx *c) {
    static uint32_t out[4];
    uint64_t s = 0x9E3779B97F4A7C15ull;
    long bad = 0;
    for (int i = 0; i < 200000; i++) {
        Ctx t = *c, u = *c;
        s ^= s << 13; s ^= s >> 7; s ^= s << 17;
        uint32_t v = (i < 64) ? (i < 32 ? (1u << i) : ~(1u << (i - 32))) : (uint32_t)s;
        t.x[0] = u.x[0] = v;
        t.x[1] = u.x[1] = (uint64_t)(uintptr_t)&out[0];
        t.x[2] = u.x[2] = (uint64_t)(uintptr_t)&out[1];
        out[0] = out[1] = 0xdeadbeef;
        morton_split32(&t);
        uint32_t e = out[0], o = out[1];
        out[0] = out[1] = 0xdeadbeef;
        f_7100b382c0(&u);
        if (e != out[0] || o != out[1] || t.x[0] != u.x[0]) {
            if (bad++ < 5) {
                printf("hostfn: TEST: morton_split32(%08x): host %08x %08x x0 %llx, game %08x %08x x0 %llx\n",
                       v, e, o, (unsigned long long)t.x[0], out[0], out[1], (unsigned long long)u.x[0]);
            }
        }
    }
#ifndef _WIN32
    struct timespec t0, t1, t2;
    Ctx t = *c;
    t.x[1] = (uint64_t)(uintptr_t)&out[0];
    t.x[2] = (uint64_t)(uintptr_t)&out[1];
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int i = 0; i < 100000; i++) {
        t.x[0] = (uint32_t)(i * 2654435761u);
        morton_split32(&t);
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    for (int i = 0; i < 100000; i++) {
        t.x[0] = (uint32_t)(i * 2654435761u);
        t.x[31] = c->x[31];
        f_7100b382c0(&t);
    }
    clock_gettime(CLOCK_MONOTONIC, &t2);
    printf("hostfn: TEST: morton_split32 %.1f ns/call, lifted original %.1f ns\n",
           ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / 1e5,
           ((t2.tv_sec - t1.tv_sec) * 1e9 + (t2.tv_nsec - t1.tv_nsec)) / 1e5);
#endif
    printf("hostfn: TEST: morton_split32 verified: 200000 values, %ld differ\n", bad);
}

void h_morton_split32(Ctx *c) {
    static int chk = -1;
    if (chk < 0) {
        chk = 0;
        if (getenv("WT_HOSTFN_CHECK")) {
            morton_check(c);
        }
    }
    uint64_t a = c->x[1], b = c->x[2];
    if (a < b + 4 && b < a + 4) {
        f_7100b382c0(c);
        return;
    }
    morton_split32(c);
}

void h_quad_walk(Ctx *c) {
    static int on = -1, chk;
    static int lifted;
    if (on < 0) {
        const char *e = getenv("WT_QUADWALK");
        chk = (getenv("WT_QUADWALK_CHECK") != NULL);
        on = !(e && !atoi(e));
    }
    int d = (int)(uint32_t)c->x[7];
    if (on && !lifted && d >= 2 && d < 16) {
        uint64_t sp = c->x[31];
        uint32_t idx = rd32(sp);
        uint64_t pa = rd64(sp + 8);
        uint64_t pb = rd64(sp + 16);
        int r = quad_state((const uint8_t *)(uintptr_t)pa, (const uint8_t *)(uintptr_t)pb,
                           (uint32_t)c->x[1], (uint32_t)c->x[2],
                           even_bits16(idx) << d, even_bits16(idx >> 1) << d, 1u << d);
        if (r >= 0) {
            if (chk) {
                lifted = 1;
                f_71007e1fe4(c);
                lifted = 0;
                if ((uint32_t)c->x[0] != (uint32_t)r) {
                    printf("quadwalk: TEST: FAILED: levels %d: %d here, %u lifted\n", d, r, (uint32_t)c->x[0]);
                }
            }
            c->x[0] = (uint32_t)r;
            return;
        }
    }
    f_71007e1fe4(c);
}
