/* CerezaPC: Debug Commands, Telemetry and Diagnostic Census (Linux First) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "hooks_common.h"
#include "hooks_debug.h"
#include "debug_cmd.h"

#define GUEST_FLOW_OBJ        0x7104379ca8ull
#define GUEST_VERSE_LAST      0x71026cb410ull
#define GUEST_VERSE_COUNT     0x71026cb400ull
#define GUEST_VERSE_RECS      0x71026cb3f0ull
#define GUEST_LOCATION_BANNER 0x7104dbb128ull
#define GUEST_MENU_PAD_ADDR   0x7104d8f4f8ull

DLLEXPORT volatile int game_presence[4] = {-1, 0, 0, 0};

B3_FN void f_71007bcc50(Ctx *c);
B3_FN void f_7100b286c0(Ctx *c);
B3_FN void f_710066f464(Ctx *c);
B3_FN void f_710081bca8(Ctx *c);
B3_FN void f_710081baf4(Ctx *c);
B3_FN void f_71006421c8(Ctx *c);
B3_FN void f_710074d490(Ctx *c);
B3_FN void f_7100b90954(Ctx *c);
B3_FN void f_7100b8fd44(Ctx *c);
B3_FN void f_7100b8f970(Ctx *c);

static void presence_tick(Ctx *c) {
    static unsigned frame;
    if (frame++ & 63) return;
    c->x[0] = GUEST_FLOW_OBJ;
    f_71007bcc50(c);
    game_presence[0] = (int)c->x[0];
    f_7100b286c0(c);
    game_presence[1] = (int)c->x[0];
    int verse = *(int *)(uintptr_t)GUEST_VERSE_LAST;
    uint64_t count = rd64(GUEST_VERSE_COUNT);
    uint64_t records = rd64(GUEST_VERSE_RECS);
    const char *record = (const char *)(uintptr_t)(records + 2320ull * (uint64_t)(int64_t)verse);
    game_presence[2] = (verse >= 0 && (uint64_t)verse < count && *(const int *)(record + 2248) != 15) ? *(const int *)(record + 68) + 1 : 0;
    game_presence[3] = *(int *)(uintptr_t)GUEST_LOCATION_BANNER;
}

static float *debug_player_pos(Ctx *c) {
    c->x[0] = c->x[1] = 0;
    f_710074d490(c);
    return c->x[0] ? (float *)(uintptr_t)(c->x[0] + 0x50) : NULL;
}

static struct { unsigned id; int n, age; float at[3]; char name[8]; } g_debug_spawn[16];
static void debug_spawns(Ctx *c) {
    for (int i = 0; i < 16; i++) {
        if (!g_debug_spawn[i].id) continue;
        unsigned id = g_debug_spawn[i].id;
        c->x[0] = 0x7104d728f0ull; c->x[1] = id; c->x[2] = 0;
        f_710081baf4(c);
        if (!(uint32_t)c->x[0]) {
            if (++g_debug_spawn[i].age > 1800) {
                printf("debug: spawn %s: its files did not load\n", g_debug_spawn[i].name);
                g_debug_spawn[i].id = 0;
            }
            continue;
        }
        float *p = debug_player_pos(c);
        int made = 0;
        for (int k = 0; p && k < g_debug_spawn[i].n; k++) {
            c->x[0] = 0x71024c1dc0ull;
            c->x[1] = (uint64_t)(uintptr_t)g_debug_spawn[i].name;
            c->x[2] = id;
            c->x[3] = 0;
            f_71006421c8(c);
            uint64_t obj = c->x[0] ? rd64(c->x[0] + 0x60) : 0;
            if (!obj) break;
            float *q = (float *)(uintptr_t)(obj + 0x50);
            for (int a = 0; a < 3; a++) {
                q[a] = p[a] + g_debug_spawn[i].at[a] + (a == 0 ? 1.5f * (float)k : 0.0f);
            }
            made++;
        }
        printf("debug: spawn %s: %d of %d made%s\n", g_debug_spawn[i].name, made, g_debug_spawn[i].n, p ? "" : " (no player here)");
        g_debug_spawn[i].id = 0;
    }
}

static uint32_t g_debug_pad, g_debug_pad_edge[2];
static int g_debug_pad_frames;

static void debug_pad(uint64_t copy, int menus) {
    uint32_t *w = (uint32_t *)(uintptr_t)copy;
    w[0] |= g_debug_pad;
    w[1] |= g_debug_pad_edge[menus];
}

void hooks_debug_pad_menu(void) {
    if (g_debug_pad) {
        debug_pad(GUEST_MENU_PAD_ADDR, 1);
        g_debug_pad_edge[1] = 0;
    }
}

static void debug_command(Ctx *c, char *line) {
    char a[64] = "", b[64] = "";
    float v[3] = {0, 0, 3};
    int n = 1, words = sscanf(line, "%*s %63s %63s", a, b);
    if (!strncmp(line, "phases", 6)) {
        for (const char *s = (const char *)(uintptr_t)0x7101324000ull, *end = (const char *)(uintptr_t)0x7101b4f000ull; s < end; s++) {
            if (s[-1] == 0 && s[0] == 'p' && dbg_phase_of(s) >= 0x100 && (s[4] == '_' || (s[4] >= 'A' && s[4] <= 'Z')) && strlen(s) < 32) {
                printf("debug: phase %s\n", s);
            }
        }
    } else if (!strncmp(line, "phase", 5) && words >= 1) {
        const char *name = words == 2 ? b : a;
        int phase = words == 2 ? (int)strtol(a, NULL, 16) : dbg_phase_of(a);
        if (phase < 0) {
            printf("debug: phase: %s does not start with a phase number\n", a);
            return;
        }
        c->x[0] = 0x71024c2220ull; c->x[1] = (uint32_t)phase; c->x[2] = (uint64_t)(uintptr_t)name;
        c->x[3] = c->x[4] = 0; c->x[5] = 0xffffffffull;
        f_710066f464(c);
        printf("debug: phase %x %s asked for\n", phase, name);
    } else if (!strncmp(line, "spawn", 5) && words >= 1) {
        unsigned id = dbg_obj_id(a);
        int slot = 0;
        sscanf(line, "%*s %*s %d %f %f %f", &n, &v[0], &v[1], &v[2]);
        while (slot < 16 && g_debug_spawn[slot].id) slot++;
        if (!id || slot == 16 || n < 1 || n > 32) {
            printf("debug: spawn: %s\n", !id ? "not an object" : slot == 16 ? "16 waiting" : "1 to 32 at once");
            return;
        }
        c->x[0] = 0x7104d728f0ull; c->x[1] = id; c->x[2] = c->x[3] = c->x[5] = 0; c->x[4] = 0xffffffffull;
        f_710081bca8(c);
        g_debug_spawn[slot].id = id; g_debug_spawn[slot].n = n; g_debug_spawn[slot].age = 0;
        memcpy(g_debug_spawn[slot].at, v, sizeof v);
        snprintf(g_debug_spawn[slot].name, sizeof g_debug_spawn[slot].name, "%.7s", a);
        printf("debug: spawn %s (%x): files asked for\n", a, id);
    } else if (!strncmp(line, "pad", 3) && words >= 1) {
        g_debug_pad_edge[0] = g_debug_pad_edge[1] = g_debug_pad = (uint32_t)strtoul(a, NULL, 16);
        g_debug_pad_frames = words == 2 && atoi(b) > 0 ? atoi(b) : 8;
        printf("debug: pad %x for %d frames\n", g_debug_pad, g_debug_pad_frames);
    } else if (!strncmp(line, "pos", 3) || !strncmp(line, "warp", 4)) {
        float *p = debug_player_pos(c);
        if (p && line[0] == 'w' && sscanf(line, "%*s %f %f %f", &v[0], &v[1], &v[2]) == 3) memcpy(p, v, sizeof v);
        if (p) printf("debug: player at %.2f %.2f %.2f\n", p[0], p[1], p[2]);
        else printf("debug: no player here\n");
    } else {
        printf("debug: command handled: %s\n", line);
    }
}

static void debug_tick(Ctx *c) {
    static const char *path;
    static int on = -1;
    static unsigned frame;
    if (on < 0) {
        path = getenv("WT_DEBUG");
        on = (path && path[0]);
        if (on) printf("debug: commands from %s\n", path);
    }
    if (!on) return;
    if (g_debug_pad) {
        debug_pad(0x7104d8f338ull, 0);
        debug_pad(0x7104d8f418ull, 0);
        debug_pad(0x7104d8f5d8ull, 0);
        g_debug_pad_edge[0] = 0;
        if (--g_debug_pad_frames <= 0) g_debug_pad = 0;
    }
    debug_spawns(c);
    if (frame++ & 7) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    char lines[32][160];
    int count = 0;
    while (count < 32 && fgets(lines[count], sizeof lines[0], f)) {
        lines[count][strcspn(lines[count], "\r\n")] = 0;
        if (lines[count][0]) count++;
    }
    fclose(f);
    remove(path);
    for (int i = 0; i < count; i++) debug_command(c, lines[i]);
    fflush(stdout);
}

void hooks_debug_tick(Ctx *c) {
    presence_tick(c);
    debug_tick(c);
}

void test_witch_time(Ctx *c) {
    static int n = -1; static double at[16], t0; static int next;
    struct timespec ts; timespec_get(&ts, TIME_UTC);
    double now = (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
    if (n < 0) {
        const char *e = getenv("RECOMPS_TEST_WITCHTIME");
        n = 0; t0 = now;
        while (e && *e && n < 16) {
            at[n++] = atof(e);
            e = strchr(e, ',');
            if (e) e++; else break;
        }
    }
    if (next >= n || now - t0 < at[next]) return;
    next++;
    uint64_t mgr = rd64(0x710249c470ull);
    Ctx keep = *c;
    c->x[0] = mgr; c->x[1] = c->x[2] = c->x[3] = c->x[4] = c->x[5] = 0;
    memset(&c->v[0], 0, sizeof c->v[0]); memset(&c->v[1], 0, sizeof c->v[1]); memset(&c->v[2], 0, sizeof c->v[2]);
    c->v[0].f[0] = 0.02f; c->v[1].f[0] = 180.0f;
    f_71007a2894(c);
    *c = keep;
    printf("test: Cereza Origins started at %.1f s\n", now - t0); fflush(stdout);
}

typedef struct { uint64_t site, field, last; } FcRec;
typedef struct { uint64_t site, visits, fields, consec, same, later, off, upds, last; double dsum, dmin, dmax; } FcSite;
#define FC_RECS (1u << 21)
#define FC_SITES (1u << 16)
static FcRec *fc_rec; static FcSite *fc_site; static volatile int fc_lock; static int fc_on = -1; static const char *fc_path;
static volatile uint64_t g_upd;
static Ctx *volatile g_clock_ctx;

static uint64_t fc_hash(uint64_t a) { a ^= a >> 33; a *= 0xff51afd7ed558ccdull; a ^= a >> 33; return a; }

static void fc_dump(void) {
    FILE *f = fopen(fc_path, "w");
    if (!f) return;
    fprintf(f, "updates %llu\n", (unsigned long long)g_upd);
    for (uint32_t i = 0; i < FC_SITES; i++) {
        FcSite *t = &fc_site[i];
        if (t->site) {
            fprintf(f, "%llx %llu %llu %llu %llu %llu %llu %llu %.6g %.6g %.6g\n",
                    (unsigned long long)t->site, (unsigned long long)t->visits, (unsigned long long)t->fields,
                    (unsigned long long)t->consec, (unsigned long long)t->same, (unsigned long long)t->later,
                    (unsigned long long)t->off, (unsigned long long)t->upds,
                    t->dsum / (double)(t->visits ? t->visits : 1), t->dmin, t->dmax);
        }
    }
    fclose(f);
}

void fps_census(Ctx *c, uint64_t site, uint64_t field, uint64_t v, int code) {
    if (fc_on <= 0) {
        if (fc_on == 0) return;
        fc_path = getenv("WT_FPS_CENSUS");
        if (fc_path && *fc_path) {
            fc_rec = (FcRec *)calloc(FC_RECS, sizeof *fc_rec);
            fc_site = (FcSite *)calloc(FC_SITES, sizeof *fc_site);
        }
        fc_on = (fc_rec && fc_site);
        if (!fc_on) return;
        printf("fps census: counter sites recorded to %s\n", fc_path);
    }
    uint64_t u = g_upd;
    double d;
    if (code) {
        uint32_t o = 0; memcpy(&o, (void *)(uintptr_t)field, (size_t)code);
        int sh = 64 - 8 * code;
        d = (double)((int64_t)((v - o) << sh) >> sh);
    } else {
        float a, b; uint32_t w = (uint32_t)v; memcpy(&a, (void *)(uintptr_t)field, 4); memcpy(&b, &w, 4);
        d = (double)b - (double)a;
        if (d != d) d = 0.0;
    }
    while (__atomic_exchange_n(&fc_lock, 1, __ATOMIC_ACQUIRE)) {}
    FcSite *t = 0;
    for (uint32_t i = (uint32_t)fc_hash(site) & (FC_SITES - 1), n = 0; n < FC_SITES; i = (i + 1) & (FC_SITES - 1), n++) {
        if (fc_site[i].site == site || !fc_site[i].site) { t = &fc_site[i]; break; }
    }
    FcRec *r = 0;
    for (uint32_t i = (uint32_t)fc_hash(site * 31 + field) & (FC_RECS - 1), n = 0; n < 64; i = (i + 1) & (FC_RECS - 1), n++) {
        if ((fc_rec[i].site == site && fc_rec[i].field == field) || !fc_rec[i].site) { r = &fc_rec[i]; break; }
    }
    if (t) {
        if (!t->site) {
            t->site = site;
            t->last = ~0ull;
            t->dmin = d;
            t->dmax = d;
        }
        t->visits++;
        t->dsum += (d < 0) ? -d : d;
        if (d < t->dmin) t->dmin = d;
        if (d > t->dmax) t->dmax = d;
        if (t->last != u) {
            t->upds++;
            t->last = u;
        }
        if (c != g_clock_ctx) {
            t->off++;
        }
        if (r && !r->site) {
            r->site = site;
            r->field = field;
            t->fields++;
        } else if (r) {
            if (r->last == u) {
                t->same++;
            } else if (r->last + 1 == u) {
                t->consec++;
            } else {
                t->later++;
            }
        }
        if (r) {
            r->last = u;
        }
    }
    __atomic_store_n(&fc_lock, 0, __ATOMIC_RELEASE);
}
