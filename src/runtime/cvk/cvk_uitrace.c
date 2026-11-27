/*
 * CerezaPC cvk — reverse-engineering aid: which texture and which part of it each draw of a screen uses (to find the
 * button pictures of the menus).
 *   CVK_UI_TRACE=<dir>         armed; nothing is written until <dir>/go exists (touch it on the screen to look at).
 *                              Then the next UI_TRACE_DRAWS draws (or UI_TRACE_MS of them) are written to <dir>/trace_<n>.txt
 *                              and <dir>/go is removed, so it can be touched again for another screen.
 *   CVK_UI_TRACE_EVERY=S       also a trace every S seconds by itself (no second terminal: stay on each screen a little longer)
 * Each draw: mode, count, the textures the fragment stage reads (guest address = the name of the CVK_DUMP_TEX png, format,
 * size), the first indices, the first four vertices of every attribute the vertex shader reads (as floats and as raw
 * words) and the first 64 bytes of uniform buffers 0..1 of both stages (a UI shader often takes its rectangle there).
 * Off: one getenv at the first draw.
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cvk_draw.h"
#include "cvk_internal.h"

#define UI_TRACE_DRAWS 4000
#define UI_TRACE_MS 400.0
#define UI_POLL_MS 250.0

static int g_state = -1;                /* -1 not read, 0 off, 1 armed, 2 tracing */
static char g_dir[512], g_go[600];
static double g_next_poll, g_started, g_every_ms, g_next_auto;
static long g_drawn, g_session;
static FILE *g_out;

static void open_session(void) {
    char path[600];
    snprintf(path, sizeof path, "%s/trace_%ld.txt", g_dir, ++g_session);
    g_out = fopen(path, "w");
    unlink(g_go);
    if (!g_out) {
        LOG_W("CVK", "UI trace: cannot write %s", path);
        return;
    }
    g_state = 2;
    g_drawn = 0;
    g_started = cvk_now_ms();
    LOG_I("CVK", "UI trace: writing %s", path);
}

static int trace_on(void) {
    if (g_state < 0) {
        const char *d = getenv("CVK_UI_TRACE");
        g_state = d && *d ? 1 : 0;
        if (g_state) {
            snprintf(g_dir, sizeof g_dir, "%s", d);
            snprintf(g_go, sizeof g_go, "%s/go", g_dir);
            const char *e = getenv("CVK_UI_TRACE_EVERY");
            g_every_ms = e && *e ? atof(e) * 1000.0 : 0.0;
            unlink(g_go);                                   /* a trigger left from an earlier run would fire at boot */
            LOG_I("CVK", "UI trace armed: touch %s on the screen to trace%s", g_go, g_every_ms > 0 ? " (and every CVK_UI_TRACE_EVERY s)" : "");
        }
    }
    if (g_state == 1) {
        double now = cvk_now_ms();
        if (now < g_next_poll) return 0;
        g_next_poll = now + UI_POLL_MS;
        if (g_every_ms > 0 && now >= g_next_auto) {
            g_next_auto = now + g_every_ms;
            open_session();
        } else if (access(g_go, F_OK) == 0) {
            open_session();
        }
    }
    if (g_state == 2 && (g_drawn >= UI_TRACE_DRAWS || cvk_now_ms() - g_started > UI_TRACE_MS)) {
        fclose(g_out);
        g_out = NULL;
        g_state = 1;
        LOG_I("CVK", "UI trace %ld done: %ld draws", g_session, g_drawn);
    }
    return g_state == 2;
}

/* n words at a guest address inside the range [base, base + size) */
static void words(const char *label, uint64_t base, uint64_t size, uint64_t at, int n) {
    if (!base || at < base || at + (uint64_t)n * 4 > base + size) return;
    const uint8_t *p = (const uint8_t *)(uintptr_t)at;
    fprintf(g_out, "    %s:", label);
    for (int i = 0; i < n; i++) {
        float f;
        memcpy(&f, p + i * 4, 4);
        fprintf(g_out, " %g", f);
    }
    fprintf(g_out, "  |");
    for (int i = 0; i < n; i++) {
        uint32_t u;
        memcpy(&u, p + i * 4, 4);
        fprintf(g_out, " %08x", u);
    }
    fprintf(g_out, "\n");
}

static void indices(const CvkDrawArgs *a) {
    if (!a->index_addr || a->index_addr < 0x1000) return;
    int sz = a->index_type == 0 ? 1 : a->index_type == 1 ? 2 : 4;
    const uint8_t *p = (const uint8_t *)(uintptr_t)a->index_addr;
    fprintf(g_out, "    indices (type %u, base vertex %d):", a->index_type, a->base_vertex);
    for (uint32_t i = 0; i < a->count && i < 12; i++) {
        uint32_t v = 0;
        memcpy(&v, p + i * sz, (size_t)sz);
        fprintf(g_out, " %u", v);
    }
    fprintf(g_out, "\n");
}

static void textures(const CvkBound *b) {
    for (int i = 0; i < 32; i++) {
        const CvkTex *t = b->tex[1][i].t;
        if (!t) continue;
        fprintf(g_out, "    tex[%d] = %llx fmt 0x%x %dx%d\n", i, (unsigned long long)t->addr, t->format, t->width, t->height);
    }
}

static void vertices(const CvkDrawState *s, const CvkDrawArgs *a) {
    uint32_t first = a->index_addr ? (uint32_t)(a->base_vertex > 0 ? a->base_vertex : 0) : a->first;
    for (int n = 0; n < 16; n++) {
        uint32_t v = s->vattr[n], fmt = v & 0xff, stream = (v >> 8) & 31, off = v >> 14;
        if (!fmt || stream >= 16 || !s->vb[stream].addr) continue;
        uint32_t stride = s->vstream[stream][0];
        for (uint32_t k = 0; k < 4; k++) {
            char label[48];
            snprintf(label, sizeof label, "attr %d fmt 0x%x v%u", n, fmt, first + k);
            words(label, s->vb[stream].addr, s->vb[stream].size, s->vb[stream].addr + (uint64_t)(first + k) * stride + off, 4);
        }
    }
}

/* every vertex the draw uses, x y of attributes 0 (position) and 5 (texture coordinate): enough to rebuild the screen */
#define UI_MAX_VERTS 2048
static void all_vertices(const CvkDrawState *s, const CvkDrawArgs *a) {
    uint32_t first = a->first, n = a->count;
    if (a->index_addr >= 0x1000) {
        int sz = a->index_type == 0 ? 1 : a->index_type == 1 ? 2 : 4;
        uint32_t hi = 0;
        for (uint32_t i = 0; i < a->count && i < UI_MAX_VERTS * 2; i++) {
            uint32_t v = 0;
            memcpy(&v, (const uint8_t *)(uintptr_t)a->index_addr + (size_t)i * sz, (size_t)sz);
            hi = v > hi ? v : hi;
        }
        first = (uint32_t)(a->base_vertex > 0 ? a->base_vertex : 0);
        n = hi + 1;
    }
    if (n > UI_MAX_VERTS) n = UI_MAX_VERTS;
    for (int at = 0; at <= 5; at += 5) {
        uint32_t v = s->vattr[at], stream = (v >> 8) & 31, off = v >> 14;
        if (!(v & 0xff) || stream >= 16 || !s->vb[stream].addr) continue;
        uint64_t base = s->vb[stream].addr, end = base + s->vb[stream].size, stride = s->vstream[stream][0];
        fprintf(g_out, "    all attr %d:", at);
        for (uint32_t k = 0; k < n; k++) {
            uint64_t p = base + (uint64_t)(first + k) * stride + off;
            if (p + 8 > end) break;
            float xy[2];
            memcpy(xy, (const void *)(uintptr_t)p, 8);
            fprintf(g_out, " %g,%g", xy[0], xy[1]);
        }
        fprintf(g_out, "\n");
    }
}

static void uniforms(const CvkDrawState *s) {
    for (int st = 0; st < 2; st++) {
        for (int k = 0; k < 2; k++) {
            const CvkRange *r = &s->ubo[st][k];
            char label[32];
            snprintf(label, sizeof label, "ubo stage %d #%d", st, k);
            if (r->addr) words(label, r->addr, r->size, r->addr, r->size < 64 ? (int)(r->size / 4) : 16);
        }
    }
}

/* cvk_draw.c: non-zero when CVK_UI_TRACE is enabled, so all texture units must be resolved */
int cvk_uitrace_armed(void) {
    if (g_state < 0) trace_on();
    return g_state != 0;
}

/* cvk_draw.c: one draw, after its textures are resolved */
void cvk_uitrace(const CvkDrawState *s, const CvkDrawArgs *a, const CvkBound *b) {
    if (!trace_on()) return;
    fprintf(g_out, "draw %ld: mode %u count %u instances %u first %u\n", g_drawn++, a->mode, a->count, a->instances, a->first);
    textures(b);
    indices(a);
    vertices(s, a);
    all_vertices(s, a);
    uniforms(s);
    fflush(g_out);
}
