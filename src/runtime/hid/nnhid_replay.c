/* CerezaPC nn::hid input recording, replay and anchor timing
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 350 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nnhid_internal.h"

static struct {
    long long poll;
    int anchor;
    uint64_t buttons;
    int lx, ly, rx, ry;                                  /* rx, ry: the camera (right stick and mouse) */
} *g_play;

static int g_play_count = -1, g_play_pos;
static FILE *g_rec;
static long long g_rec_poll, g_rec_mark = -1;
static uint64_t g_rec_buttons = ~0ull;
static int g_rec_lx, g_rec_ly, g_rec_rx, g_rec_ry;
static int g_anchor = -1, g_anchor_class = -1, g_anchor_cand = -1, g_anchor_run;
static long long g_anchor_poll, g_anchor_cand_poll;

/* [game] the game's random generator: one u32 state, x = x * 1664525 + 1013904223, inlined at every use (e.g.
 * 0x710020f964); seeded with the low half of GetSystemTick at start (0x7101000bfc). A route sets it at every anchor,
 * so the seed and the draws made during a load of varying length are the same in every run (a QTE's direction). */
#define GAME_RANDOM_STATE 0x71050cc600ull

static void route_random_reset(int anchor) {
    static int route = -1;                               /* not in normal play: it records input_last.rec too */
    if (route < 0) route = (getenv("WT_PLAY") != NULL || getenv("WT_REC") != NULL) && !getenv("WT_PAD_SELFTEST");
    if (!route) return;
    *(volatile uint32_t *)(uintptr_t)GAME_RANDOM_STATE = 0x2545f491u + (uint32_t)anchor;
}

static int draw_class(long d) {
    return (d <= 12) ? 0 : (d <= 60) ? 1 : (d <= 240) ? 2 : 3;
}

static void anchor_tick(void) {
    if (g_anchor < 0) {                                  /* the first poll: boot (the opening movie is skipped from a save) */
        g_anchor = 0;
        g_anchor_poll = g_rec_poll;
        g_anchor_class = -1;
        g_anchor_cand = -1;
        printf("input anchor 0 at poll %lld: first poll\n", g_rec_poll);
        route_random_reset(0);
        return;
    }
    if (nnhid_frame_draws_seen() < 0) return;           /* no frame presented yet */
    int cls = draw_class(nnhid_frame_draws_seen());
    if (cls == g_anchor_class) {
        g_anchor_cand = -1;
        return;
    }
    if (cls != g_anchor_cand) {
        g_anchor_cand = cls;
        g_anchor_run = 0;
        g_anchor_cand_poll = g_rec_poll;
    }
    if (++g_anchor_run >= 30) {
        static const char *const names[4] = {"black", "low", "mid", "high"};
        g_anchor_class = cls;
        g_anchor_cand = -1;
        g_anchor++;
        g_anchor_poll = g_anchor_cand_poll;
        printf("input anchor %d at poll %lld: %s (%d draws per frame)\n",
               g_anchor, g_anchor_poll, names[cls], nnhid_frame_draws_seen());
        route_random_reset(g_anchor);
    }
}

void nnhid_record_or_replay(uint64_t *buttons, int *lx, int *ly, int *rx, int *ry) {
    if (g_play_count < 0) {
        const char *play = getenv("WT_PLAY"), *rec = getenv("WT_REC");
        g_play_count = 0;
        FILE *f = play ? fopen(play, "r") : NULL;
        if (f) {
            char line[256];
            int cap = 0;
            while (fgets(line, sizeof(line), f)) {
                long long poll;
                unsigned long long b;
                int x, y, cx = 0, cy = 0, anchor = -1;
                if (line[0] == '#') continue;
                if (sscanf(line, "a %d %lld %llx %d %d %d %d", &anchor, &poll, &b, &x, &y, &cx, &cy) < 5 &&
                    (anchor = -1, sscanf(line, "%lld %llx %d %d", &poll, &b, &x, &y) != 4)) {
                    continue;
                }
                if (g_play_count == cap) {
                    cap = cap ? cap * 2 : 1024;
                    g_play = (void *)realloc(g_play, (size_t)cap * sizeof(*g_play));
                }
                g_play[g_play_count].poll = poll;
                g_play[g_play_count].anchor = anchor;
                g_play[g_play_count].buttons = b;
                g_play[g_play_count].lx = x;
                g_play[g_play_count].ly = y;
                g_play[g_play_count].rx = cx;
                g_play[g_play_count++].ry = cy;
            }
            fclose(f);
            printf("input replay: %d changes from %s\n", g_play_count, play);
        } else if (play) {
            printf("input replay: cannot open %s\n", play);
        }
        /* a scripted run (WT_SEQ, WT_SCRIPT, WT_PRESS) keeps the player's last recording unless WT_REC names a file */
        int scripted = getenv("WT_SEQ") || getenv("WT_SCRIPT") || getenv("WT_PRESS");
        if (!g_play_count && (rec || !scripted)) {
            g_rec = fopen(rec ? rec : "input_last.rec", "w");
            if (g_rec) {
                fprintf(g_rec, "# a <anchor> <polls since the anchor> <buttons hex> <lx> <ly> <rx> <ry>   "
                               "(see nnhid.c; replay with WT_PLAY=<this file>)\n");
                fflush(g_rec);
            }
        }
    }

    g_rec_poll++;
    if (g_rec_mark < 0 && nnhid_mark_seen("movie")) g_rec_mark = g_rec_poll;
    anchor_tick();

    long long rel = (g_rec_mark < 0) ? g_rec_poll - 1000000 : g_rec_poll - g_rec_mark;
    long long since = g_rec_poll - g_anchor_poll;

    if (g_play_count > 0) {
        while (g_play_pos < g_play_count) {
            /* WT_PLAY_POLLS=k: one recorded poll is k polls now (a route recorded at 30 fps replayed at 60: k = 2) */
            static long long k = -1;
            if (k < 0) k = getenv("WT_PLAY_POLLS") && atoll(getenv("WT_PLAY_POLLS")) > 0 ? atoll(getenv("WT_PLAY_POLLS")) : 1;
            int due = (g_play[g_play_pos].anchor < 0)
                ? (g_play[g_play_pos].poll * k <= rel)
                : (g_anchor > g_play[g_play_pos].anchor ||
                   (g_anchor == g_play[g_play_pos].anchor && since >= g_play[g_play_pos].poll * k));
            if (!due) break;
            if (g_play[g_play_pos].buttons) {                /* stick-only changes are too many to log */
                printf("input replay: poll %lld (anchor %d + %lld) buttons %llx stick %d %d\n",
                       g_rec_poll, g_anchor, since,
                       (unsigned long long)g_play[g_play_pos].buttons,
                       g_play[g_play_pos].lx, g_play[g_play_pos].ly);
            }
            g_play_pos++;
        }
        if (g_play_pos > 0 && (g_play[g_play_pos - 1].anchor >= 0 || g_play[g_play_pos - 1].poll >= 0)) {
            *buttons = g_play[g_play_pos - 1].buttons;
            *lx = g_play[g_play_pos - 1].lx;
            *ly = g_play[g_play_pos - 1].ly;
            *rx = g_play[g_play_pos - 1].rx;
            *ry = g_play[g_play_pos - 1].ry;
        } else {
            *buttons = 0;
            *lx = 0;
            *ly = 0;
            *rx = 0;
            *ry = 0;
        }
        return;
    }

    if (g_rec && g_anchor >= 0 && (*buttons != g_rec_buttons || *lx != g_rec_lx || *ly != g_rec_ly ||
                                   *rx != g_rec_rx || *ry != g_rec_ry)) {
        g_rec_buttons = *buttons;
        g_rec_lx = *lx;
        g_rec_ly = *ly;
        g_rec_rx = *rx;
        g_rec_ry = *ry;
        fprintf(g_rec, "a %d %lld %llx %d %d %d %d\n", g_anchor, since, (unsigned long long)*buttons, *lx, *ly, *rx, *ry);
        fflush(g_rec);
    }
}
