/*
 * CerezaPC — the info overlay's box (see overlay_draw.h).
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "third_party/stb_truetype.h"
#include "overlay_draw.h"

static const unsigned char k_font_reg[] = {         /* Source Sans 3 Regular and SemiBold (SIL OFL 1.1, third_party/OFL-SourceSans3.txt) */
#embed "third_party/SourceSans3-pcmenu.ttf"
};
static const unsigned char k_font_bold[] = {
#embed "third_party/SourceSans3-SemiBold-pcmenu.ttf"
};

typedef struct { uint8_t b, g, r; } Rgb;
static const Rgb C_GROUND = {32, 26, 26}, C_EDGE = {126, 101, 81}, C_TEXT = {223, 228, 233}, C_DIM = {144, 143, 154};

static stbtt_fontinfo g_reg, g_bold;
static int g_ready;

static int fonts_ready(void) {
    if (g_ready) return 1;
    g_ready = stbtt_InitFont(&g_reg, k_font_reg, stbtt_GetFontOffsetForIndex(k_font_reg, 0)) &&
              stbtt_InitFont(&g_bold, k_font_bold, stbtt_GetFontOffsetForIndex(k_font_bold, 0));
    return g_ready;
}

static int codepoint(unsigned char c) { return c >= 32 && c < 127 ? c : '?'; }

static float text_width(const stbtt_fontinfo *f, const char *s, float px) {
    float sc = stbtt_ScaleForPixelHeight(f, px), w = 0;
    int prev = 0, adv, lsb;
    for (; *s; s++) {
        int c = codepoint((unsigned char)*s);
        if (prev) w += sc * stbtt_GetCodepointKernAdvance(f, prev, c);
        stbtt_GetCodepointHMetrics(f, c, &adv, &lsb);
        w += adv * sc;
        prev = c;
    }
    return w;
}

/* The text at x with its baseline at `base`: each glyph's coverage is the opacity of the colour over the box. */
static void draw_text(uint8_t *img, int W, int H, const stbtt_fontinfo *f, float x, int base, const char *s, float px, Rgb col) {
    static uint8_t cover[96 * 96];
    float sc = stbtt_ScaleForPixelHeight(f, px);
    int prev = 0, adv, lsb;
    for (; *s; s++) {
        int c = codepoint((unsigned char)*s), x0, y0, x1, y1;
        if (prev) x += sc * stbtt_GetCodepointKernAdvance(f, prev, c);
        float fx = x - floorf(x);
        stbtt_GetCodepointBitmapBoxSubpixel(f, c, sc, sc, fx, 0, &x0, &y0, &x1, &y1);
        int gw = x1 - x0, gh = y1 - y0;
        if (gw > 0 && gh > 0 && gw <= 96 && gh <= 96) {
            stbtt_MakeCodepointBitmapSubpixel(f, cover, gw, gh, gw, sc, sc, fx, 0, c);
            for (int j = 0; j < gh; j++) for (int i = 0; i < gw; i++) {
                int px_x = (int)floorf(x) + x0 + i, px_y = base + y0 + j;
                if (px_x < 0 || px_y < 0 || px_x >= W || px_y >= H || !cover[j * gw + i]) continue;
                float a = cover[j * gw + i] / 255.0f;
                uint8_t *p = img + ((size_t)px_y * W + px_x) * 4;
                p[0] = (uint8_t)(p[0] + (col.b - p[0]) * a);
                p[1] = (uint8_t)(p[1] + (col.g - p[1]) * a);
                p[2] = (uint8_t)(p[2] + (col.r - p[2]) * a);
            }
        }
        stbtt_GetCodepointHMetrics(f, c, &adv, &lsb);
        x += adv * sc;
        prev = c;
    }
}

int overlay_draw(const OverlayLine *lines, int n, float scale, uint8_t **px, int *w, int *h) {
    if (n < 1 || !fonts_ready()) return 0;
    const float head_px = 24 * scale, row_px = 15 * scale, pad = 11 * scale, bar = 4 * scale, gap = 14 * scale;
    const float head_h = 30 * scale, row_h = 20 * scale;
    float label_w = 0, widest = 0;
    for (int i = 1; i < n; i++) if (lines[i].label) { float lw = text_width(&g_reg, lines[i].label, row_px); if (lw > label_w) label_w = lw; }
    for (int i = 0; i < n; i++) {
        float lw = i == 0 ? text_width(&g_bold, lines[i].value, head_px)
                          : label_w + gap + text_width(&g_reg, lines[i].value, row_px);
        if (lw > widest) widest = lw;
    }
    int W = (int)(bar + pad * 2 + widest) + 1, H = (int)(pad * 2 + head_h + (n - 1) * row_h) + 1;
    uint8_t *img = realloc(*px, (size_t)W * H * 4);
    if (!img) return 0;
    *px = img;
    for (int i = 0; i < W * H; i++) {
        img[i * 4 + 0] = C_GROUND.b; img[i * 4 + 1] = C_GROUND.g; img[i * 4 + 2] = C_GROUND.r; img[i * 4 + 3] = 255;
    }
    for (int j = 0; j < H; j++) for (int i = 0; i < (int)bar; i++) {           /* the slate stripe, as the menu's brush */
        uint8_t *p = img + ((size_t)j * W + i) * 4;
        p[0] = C_EDGE.b; p[1] = C_EDGE.g; p[2] = C_EDGE.r;
    }
    float x0 = bar + pad, y = pad;
    draw_text(img, W, H, &g_bold, x0, (int)(y + head_h * 0.72f), lines[0].value, head_px, C_TEXT);
    y += head_h;
    for (int i = 1; i < n; i++, y += row_h) {
        int base = (int)(y + row_h * 0.74f);
        if (lines[i].label) draw_text(img, W, H, &g_reg, x0, base, lines[i].label, row_px, C_DIM);
        draw_text(img, W, H, &g_reg, x0 + label_w + gap, base, lines[i].value, row_px, C_TEXT);
    }
    *w = W;
    *h = H;
    return 1;
}
