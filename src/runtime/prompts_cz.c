/* PlayStation / Xbox / keyboard button prompts for Bayonetta Origins (Cereza), no mod needed.
 *
 * Every button picture of the game comes from one strip, 64 x 2048 RGBA8 (found with CVK_UI_TRACE + CVK_DUMP_TEX): 46 cells,
 * one every 44 texels from the top, the picture in alpha (RGB white; the game tints it with the vertex colour). Cells:
 *   0 MINUS  1 B  2 A  3 Y  4 X  5 L  6 R  7 ZL  8 ZR  9 PLUS
 *   10..17 left stick: plain, up, down, left, right, up+down, left+right, pressed     18..25 right stick, the same
 *   26..32 d-pad: plain, up, down, left, right, up+down, left+right    33..36 arrows up, down, left, right   37 small + 38 slash
 *   39..45 where a face button sits: all four, top, bottom, left, right, top+bottom, left+right
 * When cvk uploads the strip (cvk_up.c, prompts_cz_upload) its texels are checked by hash, the game's picture kept, and the
 * cells of the family in use painted over in the guest memory, so the upload takes them. prompts_tick (prompts.c, from
 * player 1's pad poll) repaints when the family, the face layout or the keyboard bindings change; the write watch of cvk
 * sees the CPU write and uploads the strip again. Pictures: prompt_art.h (plain shapes, no artwork in the repository).
 * Linux First: POSIX / C11. Budget: <= 350 lines (hook module). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cereza_log.h"
#include "nnpad.h"
#include "prompt_art.h"
#include "tex_decode.h"

int nnpad_mouse_cfg(float *sens, int *invert);
void prompts_key_label(int vk, char *out);
void cvk_watch_mark(uint64_t addr, uint64_t size);

#define CZ_W 64
#define CZ_H 2048
#define CZ_FMT 0x25                                 /* RGBA8 */
#define CZ_PITCH 44                                 /* texels from one cell to the next */
#define CZ_BYTES (CZ_W * CZ_H * 4)
#define CZ_HASH 0x8f2353b7a9740c65ull               /* FNV-1a of the game's strip, linear RGBA8 */

enum { C_MINUS, C_B, C_A, C_Y, C_X, C_L, C_R, C_ZL, C_ZR, C_PLUS, C_LSTICK = 10, C_RSTICK = 18, C_DPAD = 26, C_DOTS = 39 };
enum { ST_PLAIN, ST_UP, ST_DOWN, ST_LEFT, ST_RIGHT, ST_UPDOWN, ST_LEFTRIGHT, ST_PRESS };
enum { D_ALL, D_TOP, D_BOTTOM, D_LEFT, D_RIGHT, D_TOPBOTTOM, D_LEFTRIGHT };

static int g_lock;                                  /* spin: a repaint is short and rare */
static uint64_t g_addr;                             /* the strip's guest address, 0 = not seen */
static TexLayout g_layout;
static uint8_t *g_orig, *g_lin;                     /* the game's picture; the one painted, linear */
static uint64_t g_sig;                              /* what g_lin holds: 0 = the game's own */

static void lock_(void) { while (__atomic_exchange_n(&g_lock, 1, __ATOMIC_ACQUIRE)) {} }
static void unlock_(void) { __atomic_store_n(&g_lock, 0, __ATOMIC_RELEASE); }

static uint64_t fnv(const uint8_t *p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

/* ---- pictures into cells */

/* RGB of a cell = its backing, as in the game's strip: the picture's outline with its holes filled, 2 texels wider (the game
 * draws it in another colour behind the button). Anything else in RGB shows as a block behind the picture. */
static void cell_backing(uint8_t *band) {
    static uint8_t v[CZ_PITCH * CZ_W];
    int x0[CZ_PITCH], x1[CZ_PITCH], y0[CZ_W], y1[CZ_W];      /* where the outline starts and ends on a row, in a column */
    for (int i = 0; i < CZ_PITCH; i++) { x0[i] = CZ_W; x1[i] = -1; }
    for (int i = 0; i < CZ_W; i++) { y0[i] = CZ_PITCH; y1[i] = -1; }
    for (int y = 0; y < CZ_PITCH; y++) {
        for (int x = 0; x < CZ_W; x++) {
            int m = 0;
            for (int j = -2; j <= 2; j++) {
                for (int i = -2; i <= 2; i++) {
                    if (i * i + j * j > 5 || y + j < 0 || y + j >= CZ_PITCH || x + i < 0 || x + i >= CZ_W) continue;
                    int a = band[((y + j) * CZ_W + x + i) * 4 + 3];
                    m = a > m ? a : m;
                }
            }
            v[y * CZ_W + x] = (uint8_t)m;
            if (m > 127) {
                x0[y] = x < x0[y] ? x : x0[y];
                x1[y] = x;
                y0[x] = y < y0[x] ? y : y0[x];
                y1[x] = y;
            }
        }
    }
    for (int y = 0; y < CZ_PITCH; y++) {
        for (int x = 0; x < CZ_W; x++) {
            int inside = x > x0[y] && x < x1[y] && y > y0[x] && y < y1[x];
            memset(band + (y * CZ_W + x) * 4, inside ? 255 : v[y * CZ_W + x], 3);
        }
    }
}

/* cell c gets the coverage picture s (S x S subsamples of a CELL x CELL cell) in alpha, at the cell's centre, 1:1 */
static void cell_put(uint8_t *lin, int c, const uint8_t *s) {
    uint8_t *band = lin + (size_t)c * CZ_PITCH * CZ_W * 4;
    int x0 = (CZ_W - CELL) / 2, y0 = (CZ_PITCH - CELL) / 2;
    memset(band, 0, (size_t)CZ_PITCH * CZ_W * 4);
    for (int y = 0; y < CELL; y++) {
        for (int x = 0; x < CELL; x++) {
            int n = 0;
            for (int j = 0; j < SS; j++) {
                for (int i = 0; i < SS; i++) n += s[(y * SS + j) * S + x * SS + i] != 0;
            }
            band[((y0 + y) * CZ_W + x0 + x) * 4 + 3] = (uint8_t)(n * 255 / (SS * SS));
        }
    }
    cell_backing(band);
}
/* The game's pictures are outlines (a ring, the letter in strokes) over a filled backing; prompt_art.h draws filled shapes
 * with the symbol cut out. hollow turns one into the other: the outline of the filled shape, RING subsamples wide, and inside
 * it what was cut out. Square erosion, row then column: cheap enough for every cell of a repaint. */
#define RING 7                                      /* subsamples: about 1.75 texels */
static int g_keep;                                  /* the picture is already an outline (the mouse): no hollow */
static void hollow(uint8_t *s) {
    static uint8_t f[S * S], e[S * S], t[S * S];
    for (int j = 0; j < S; j++) {                   /* f: the shape with its holes filled, row span and column span */
        int a = S, b = -1;
        for (int i = 0; i < S; i++) if (s[j * S + i]) { a = i < a ? i : a; b = i; }
        for (int i = 0; i < S; i++) f[j * S + i] = i >= a && i <= b;
    }
    for (int i = 0; i < S; i++) {
        int a = S, b = -1;
        for (int j = 0; j < S; j++) if (s[j * S + i]) { a = j < a ? j : a; b = j; }
        for (int j = 0; j < S; j++) f[j * S + i] = f[j * S + i] && j >= a && j <= b;
    }
    for (int j = 0; j < S; j++) {                   /* e: f eroded by RING */
        for (int i = 0; i < S; i++) {
            int ok = 1;
            for (int k = -RING; k <= RING && ok; k++) ok = i + k >= 0 && i + k < S && f[j * S + i + k];
            t[j * S + i] = (uint8_t)ok;
        }
    }
    for (int j = 0; j < S; j++) {
        for (int i = 0; i < S; i++) {
            int ok = 1;
            for (int k = -RING; k <= RING && ok; k++) ok = j + k >= 0 && j + k < S && t[(j + k) * S + i];
            e[j * S + i] = (uint8_t)ok;
        }
    }
    for (int n = 0; n < S * S; n++) s[n] = (uint8_t)((f[n] && !e[n]) || (e[n] && !s[n]));
}
/* a key: its name in a ring, the size of the game's round buttons (larger for three or four letters) */
static void round_key(uint8_t *s, const char *t) {
    disc(s, 20, 20, strlen(t) > 2 ? 12.5f : 10.5f, 1);
    text(s, t);
}
static void mouse_pic(uint8_t *s, int button) {
    mouse(s, button);
    g_keep = 1;
}

static void cell_copy(uint8_t *lin, int to, int from) {
    memcpy(lin + (size_t)to * CZ_PITCH * CZ_W * 4, g_orig + (size_t)from * CZ_PITCH * CZ_W * 4, (size_t)CZ_PITCH * CZ_W * 4);
}

static int bound(int idx) {
    int v = nnpad_kb_vk(idx);
    return v & 0xff ? v & 0xff : v >> 8 & 0xff;
}
/* the first key bound to [keyboard] entry idx: a keycap, or the mouse for its buttons */
static void key(uint8_t *s, int idx) {
    int vk = bound(idx);
    char t[8];
    if (vk == 1 || vk == 2 || vk == 4) {
        mouse_pic(s, vk == 4 ? 3 : vk);
        return;
    }
    prompts_key_label(vk, t);
    round_key(s, t);
}
/* the first letter of the keys of several entries: "WASD" */
static void keys(uint8_t *s, const int *idx, int n) {
    char t[5] = "", l[8];
    for (int i = 0; i < n; i++) {
        prompts_key_label(bound(idx[i]), l);
        t[i] = l[0] ? l[0] : ' ';
    }
    round_key(s, t);
}

typedef void Face(uint8_t *);
#define PIC(cell, draw) do { memset(s, 0, S * S); g_keep = 0; draw; if (!g_keep) hollow(s); cell_put(lin, (cell), s); } while (0)

/* a stick's eight cells from keys: first = its [keyboard] left entry (left, up, right, down follow); moused: the mouse */
static void stick(uint8_t *lin, uint8_t *s, int c0, int first, int press, int moused) {
    const int l = first, u = first + 1, r = first + 2, d = first + 3, all[4] = {u, l, d, r}, ud[2] = {u, d}, lr[2] = {l, r};
    if (moused) {
        for (int i = ST_PLAIN; i < ST_PRESS; i++) PIC(c0 + i, mouse_pic(s, 0));
    } else {
        PIC(c0 + ST_PLAIN, keys(s, all, 4));
        PIC(c0 + ST_UP, key(s, u));
        PIC(c0 + ST_DOWN, key(s, d));
        PIC(c0 + ST_LEFT, key(s, l));
        PIC(c0 + ST_RIGHT, key(s, r));
        PIC(c0 + ST_UPDOWN, keys(s, ud, 2));
        PIC(c0 + ST_LEFTRIGHT, keys(s, lr, 2));
    }
    PIC(c0 + ST_PRESS, key(s, press));
}

static void paint_keyboard(uint8_t *lin, uint8_t *s) {
    static const int dpad_all[4] = {13, 12, 15, 14}, dpad_ud[2] = {13, 15}, dpad_lr[2] = {12, 14};
    PIC(C_A, key(s, 0));
    PIC(C_B, key(s, 1));
    PIC(C_X, key(s, 2));
    PIC(C_Y, key(s, 3));
    PIC(C_L, key(s, 6));
    PIC(C_R, key(s, 7));
    PIC(C_ZL, key(s, 8));
    PIC(C_ZR, key(s, 9));
    PIC(C_PLUS, key(s, 10));
    PIC(C_MINUS, key(s, 11));
    stick(lin, s, C_LSTICK, 16, 4, 0);
    stick(lin, s, C_RSTICK, 20, 5, nnpad_mouse_cfg(NULL, NULL));
    PIC(C_DPAD + ST_PLAIN, keys(s, dpad_all, 4));
    PIC(C_DPAD + ST_UP, key(s, 13));
    PIC(C_DPAD + ST_DOWN, key(s, 15));
    PIC(C_DPAD + ST_LEFT, key(s, 12));
    PIC(C_DPAD + ST_RIGHT, key(s, 14));
    PIC(C_DPAD + ST_UPDOWN, keys(s, dpad_ud, 2));
    PIC(C_DPAD + ST_LEFTRIGHT, keys(s, dpad_lr, 2));
    PIC(C_DOTS + D_TOP, key(s, 2));                 /* where a button sits (positional: X top, B bottom, Y left, A right): its key */
    PIC(C_DOTS + D_BOTTOM, key(s, 1));
    PIC(C_DOTS + D_LEFT, key(s, 3));
    PIC(C_DOTS + D_RIGHT, key(s, 0));
}

/* family: 2 PlayStation, 3 Xbox, 4 keyboard. by_letter: A is the bottom button (nnpad_prompts_by_letter) */
static void paint(uint8_t *lin, int family, int by_letter) {
    uint8_t *s = malloc(S * S);
    if (!s) return;
    memcpy(lin, g_orig, CZ_BYTES);
    if (family == 4) {
        paint_keyboard(lin, s);
    } else if (family == 2) {
        Face *a = by_letter ? ps_cross : ps_circle, *b = by_letter ? ps_circle : ps_cross;
        Face *x = by_letter ? ps_square : ps_triangle, *y = by_letter ? ps_triangle : ps_square;
        PIC(C_A, a(s));
        PIC(C_B, b(s));
        PIC(C_X, x(s));
        PIC(C_Y, y(s));
        PIC(C_PLUS, bars_across(s));
        PIC(C_MINUS, bars_up(s));
        PIC(C_L, bumper(s, "L1"));
        PIC(C_R, bumper(s, "R1"));
        PIC(C_ZL, trigger(s, "L2"));
        PIC(C_ZR, trigger(s, "R2"));
    } else {
        if (!by_letter) {                           /* by position: Switch A (right) is Xbox B, and so on; the letters are the game's */
            cell_copy(lin, C_A, C_B);
            cell_copy(lin, C_B, C_A);
            cell_copy(lin, C_X, C_Y);
            cell_copy(lin, C_Y, C_X);
        }
        PIC(C_PLUS, bars_across(s));
        PIC(C_MINUS, view(s));
        PIC(C_L, bumper(s, "LB"));
        PIC(C_R, bumper(s, "RB"));
        PIC(C_ZL, trigger(s, "LT"));
        PIC(C_ZR, trigger(s, "RT"));
    }
    if (by_letter && family != 4) {                 /* the pictures of WHERE a button sits change places like the buttons */
        cell_copy(lin, C_DOTS + D_RIGHT, C_DOTS + D_BOTTOM);
        cell_copy(lin, C_DOTS + D_BOTTOM, C_DOTS + D_RIGHT);
        cell_copy(lin, C_DOTS + D_TOP, C_DOTS + D_LEFT);
        cell_copy(lin, C_DOTS + D_LEFT, C_DOTS + D_TOP);
        cell_copy(lin, C_DOTS + D_LEFTRIGHT, C_DOTS + D_TOPBOTTOM);
        cell_copy(lin, C_DOTS + D_TOPBOTTOM, C_DOTS + D_LEFTRIGHT);
    }
    free(s);
}

/* ---- what is wanted, and the strip in guest memory */

/* 0 = the game's own pictures; else family, layout and (keyboard) the bindings */
static uint64_t wanted(int *family, int *by_letter) {
    *family = nnpad_button_prompts();
    *by_letter = *family > 1 && *family < 4 && nnpad_prompts_by_letter();
    if (*family < 2 || *family > 4) return 0;
    uint64_t sig = (uint64_t)*family * 2 + (uint64_t)*by_letter;
    if (*family == 4) {
        for (int i = 0; i < 25; i++) sig = sig * 31 + (uint64_t)nnpad_kb_vk(i);
        sig = sig * 2 + (uint64_t)nnpad_mouse_cfg(NULL, NULL);
    }
    return sig;
}

/* lock held: g_lin made for sig and written into the guest's strip */
static void show(uint64_t sig, int family, int by_letter) {
    if (sig) paint(g_lin, family, by_letter);
    else memcpy(g_lin, g_orig, CZ_BYTES);
    tex_swizzle_level(&g_layout, 0, g_lin, (uint8_t *)(uintptr_t)g_addr + g_layout.lvl_offset[0]);
    g_sig = sig;
}

static const char *family_name(int family) {
    return family == 2 ? "PlayStation" : family == 3 ? "Xbox" : family == 4 ? "keyboard" : "Switch";
}

/* cvk_up.c, before a texture's texels are uploaded: is it the strip? Then the wanted pictures go into it first */
void prompts_cz_upload(uint64_t addr, const TexLayout *L) {
    if (L->width != CZ_W || L->height != CZ_H || L->format != CZ_FMT || L->levels < 1 || !addr) return;
    if (L->lvl_linear_size[0] != CZ_BYTES || L->lvl_offset[0] + L->lvl_size[0] > L->size) return;
    if (!g_orig && !(g_orig = malloc(CZ_BYTES))) return;
    if (!g_lin && !(g_lin = malloc(CZ_BYTES))) return;
    int family, by_letter;
    uint64_t sig = wanted(&family, &by_letter);
    lock_();
    uint8_t *lin = malloc(CZ_BYTES);
    if (lin) tex_deswizzle_level(L, 0, (const uint8_t *)(uintptr_t)addr + L->lvl_offset[0], lin);
    if (lin && addr == g_addr && !memcmp(lin, g_lin, CZ_BYTES)) {
        free(lin);                                  /* our own write coming back: nothing to do */
        unlock_();
        return;
    }
    uint64_t h = lin ? fnv(lin, CZ_BYTES) : 0;
    if (h != CZ_HASH) {
        if (addr == g_addr) g_addr = 0;             /* the memory holds something else now */
        unlock_();
        if (lin) LOG_D("PROMPTS", "64x2048 RGBA8 texture %llx: hash %016llx, not the button strip", (unsigned long long)addr,
                       (unsigned long long)h);
        free(lin);
        return;
    }
    memcpy(g_orig, lin, CZ_BYTES);
    free(lin);
    g_addr = addr;
    g_layout = *L;
    show(sig, family, by_letter);
    unlock_();
    LOG_I("PROMPTS", "button strip found at %llx: %s pictures%s", (unsigned long long)addr, family_name(sig ? family : 1),
          by_letter ? ", face buttons by printed letter" : "");
}

/* prompts.c prompts_tick: the family, the layout or the bindings may have changed */
void prompts_cz_tick(void) {
    if (!__atomic_load_n(&g_addr, __ATOMIC_ACQUIRE)) return;
    int family, by_letter;
    uint64_t sig = wanted(&family, &by_letter);
    lock_();
    if (!g_addr || sig == g_sig) {
        unlock_();
        return;
    }
    show(sig, family, by_letter);
    uint64_t addr = g_addr, size = g_layout.size;
    unlock_();
    cvk_watch_mark(addr, size);                     /* uploaded again at its next use */
    LOG_I("PROMPTS", "button pictures: %s%s", family_name(sig ? family : 1), by_letter ? ", face buttons by printed letter" : "");
}
