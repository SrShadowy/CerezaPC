/* The pictures painted into the button strip (prompts_cz.c): the game's style, an outline over a filled backing.
 * Plain shapes from prompt_art.h; no artwork in the repository.
 * Linux First: POSIX / C11. Budget: <= 300 lines. */
#include <string.h>

#include "prompt_art.h"
#include "prompts_cz.h"


/* RGB of a cell = its backing, as in the game's strip: the inside of the picture's outline, filled (the game draws it in
 * another colour behind the button; the outline itself stays the outer edge). Anything else in RGB shows as a block or a
 * second ring around the picture. */
static void cell_backing(uint8_t *band) {
    int x0[CZ_PITCH], x1[CZ_PITCH], y0[CZ_W], y1[CZ_W];      /* where the outline starts and ends on a row, in a column */
    for (int i = 0; i < CZ_PITCH; i++) { x0[i] = CZ_W; x1[i] = -1; }
    for (int i = 0; i < CZ_W; i++) { y0[i] = CZ_PITCH; y1[i] = -1; }
    for (int y = 0; y < CZ_PITCH; y++) {
        for (int x = 0; x < CZ_W; x++) {
            if (band[(y * CZ_W + x) * 4 + 3] <= 127) continue;
            x0[y] = x < x0[y] ? x : x0[y];
            x1[y] = x;
            y0[x] = y < y0[x] ? y : y0[x];
            y1[x] = y;
        }
    }
    for (int y = 0; y < CZ_PITCH; y++) {
        for (int x = 0; x < CZ_W; x++) {
            int inside = x >= x0[y] && x <= x1[y] && y >= y0[x] && y <= y1[x];
            memset(band + (y * CZ_W + x) * 4, inside ? 255 : 0, 3);
        }
    }
}

/* cell c gets the coverage picture s in alpha, at the cell's centre, PIC_SCALE times larger: prompt_art.h's round buttons
 * (radius 10.5 of 40) come out the size of the game's own (about 26 texels across) */
#define PIC_SCALE 1.18f
void cz_cell_put(uint8_t *lin, int c, const uint8_t *s) {
    uint8_t *band = lin + (size_t)c * CZ_PITCH * CZ_W * 4;
    memset(band, 0, (size_t)CZ_PITCH * CZ_W * 4);
    for (int y = 0; y < CZ_PITCH; y++) {
        for (int x = 0; x < CZ_PITCH; x++) {
            int sx0 = (int)(((x - CZ_PITCH / 2.0f) / PIC_SCALE + CELL / 2.0f) * SS), sx1 = (int)(((x + 1 - CZ_PITCH / 2.0f) / PIC_SCALE + CELL / 2.0f) * SS);
            int sy0 = (int)(((y - CZ_PITCH / 2.0f) / PIC_SCALE + CELL / 2.0f) * SS), sy1 = (int)(((y + 1 - CZ_PITCH / 2.0f) / PIC_SCALE + CELL / 2.0f) * SS);
            int n = 0, all = 0;
            for (int j = sy0; j < sy1; j++) {
                for (int i = sx0; i < sx1; i++) {
                    all++;
                    n += i >= 0 && i < S && j >= 0 && j < S && s[j * S + i];
                }
            }
            band[(y * CZ_W + (CZ_W - CZ_PITCH) / 2 + x) * 4 + 3] = (uint8_t)(all ? n * 255 / all : 0);
        }
    }
    cell_backing(band);
}
/* The game's pictures are outlines (a ring, the letter in strokes) over a filled backing; prompt_art.h draws filled shapes
 * with the symbol cut out. hollow turns one into the other: the outline of the filled shape, RING subsamples wide, and inside
 * it what was cut out. Square erosion, row then column: cheap enough for every cell of a repaint. */
#define RING 7                                      /* subsamples: about 1.75 texels */
void cz_hollow(uint8_t *s) {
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

#define RING_R 11.0f                                /* the ring of keys and the mouse: about the game's own round buttons */

/* a name inside the ring: smaller strokes than prompt_art.h's text(), which fills a whole button. Cut out of the disc, so
 * cz_hollow turns them into strokes. Per length: letter scale, stroke, gap */
static void small_text(uint8_t *s, const char *t) {
    static const float size[5][3] = {{0}, {1.5f, 1.9f, 0}, {1.1f, 1.6f, 1.5f}, {.82f, 1.35f, 1.1f}, {.7f, 1.2f, .9f}};
    int n = (int)strlen(t);
    if (n < 1 || n > 4) return;
    float k = size[n][0], w = size[n][1], gap = size[n][2], x0 = (CELL - n * 4 * k - (n - 1) * gap) / 2, y0 = (CELL - 6 * k) / 2;
    for (int i = 0; i < n; i++) {
        float ox = x0 + i * (4 * k + gap);
        for (const char *p = letter(t[i]); p[0] && p[2] && p[3]; p += 3) {
            if (p[2] != ' ') continue;
            seg(s, ox + hex(p[0]) * k / 2, y0 + hex(p[1]) * k / 2, ox + hex(p[3]) * k / 2, y0 + hex(p[4]) * k / 2, w, 0);
        }
    }
}

void cz_key(uint8_t *s, const char *name) {
    disc(s, 20, 20, RING_R, 1);
    small_text(s, name);
}

/* the body's outline, the line between the buttons and the pressed button, cut out of the disc */
void cz_mouse(uint8_t *s, int button) {
    disc(s, 20, 20, RING_R, 1);
    box(s, 15.8f, 12.8f, 24.2f, 27.2f, 4.2f, 0);
    box(s, 17.1f, 14.1f, 22.9f, 25.9f, 2.9f, 1);
    seg(s, 16.5f, 19.6f, 23.5f, 19.6f, 1.2f, 0);
    if (button == 3) {
        seg(s, 20, 14.6f, 20, 17.8f, 2.2f, 0);
    } else {
        seg(s, 20, 13.4f, 20, 19.6f, 1.2f, 0);
    }
    if (button == 1) box(s, 17.1f, 14.1f, 20, 19.6f, 1, 0);
    if (button == 2) box(s, 20, 14.1f, 22.9f, 19.6f, 1, 0);
}
