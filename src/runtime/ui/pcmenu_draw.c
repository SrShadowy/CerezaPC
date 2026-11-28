#include "pcmenu_internal.h"

static uint8_t *g_pbg;
static int g_pbg_w, g_pbg_h;
static unsigned g_pbg_ver = ~0u;     /* the panel's ground, once a size */
static Layer g_words;                /* over the ground: the words, once a version */
static uint8_t *g_bg;
static int g_bg_w, g_bg_h;

float pcm_scale_of(int W, int H) {
    float s = (float)W / 1280.0f < (float)H / 720.0f ? (float)W / 1280.0f : (float)H / 720.0f;
    return s < 0.45f ? 0.45f : s;
}

float pcm_panel_edge(float s) { return 300 * s; }      /* the slanted edge's x at the top of the window */

void pcm_drop_pbg(void) { free(g_pbg); g_pbg = NULL; }
void pcm_drop_bg(void)  { free(g_bg); g_bg = NULL; }
const Layer *pcm_words_layer(void) { return &g_words; }

static void stage_edge(int W, int H, float s, float x_top) {
    const Rgb sheet = {234, 239, 243};
    for (int j = 0; j < H; j++) {
        float e = x_top + j * TAN22 + (pcm_smooth_noise(j / (46.0f * s), 77) - 0.5f) * 6 * s;
        int i0 = (int)ceilf(e);
        pcm_rect(i0, j, W - i0, 1, sheet, 1);                  /* opaque: the game's picture must not show through the rows */
        pcm_put(i0 - 1, j, sheet, i0 - e);
        for (int k = 1; k < (int)(18 * s); k++) {
            float f = 1 - k / (18 * s);
            pcm_put(i0 - k, j, P_INK, f * f * 0.16f);
        }
    }
    pcm_paper_grain(W, H);
}

static void stage_ground(int W, int H, float s) {
    int pw, ph;
    uint8_t *px = pcm_panel_buf(&pw, &ph);
    if (!g_pcm.back) { pcm_paper_ground(W, H, s); return; }
    for (int y = 0; y < H; y++) {
        const uint8_t *src = g_pcm.back + (size_t)(y * g_pcm.back_h / H) * g_pcm.back_w * 4;
        float ex = pcm_panel_edge(s) + y * TAN22;
        for (int x = 0; x < W; x++) {
            const uint8_t *q = src + (size_t)(x * g_pcm.back_w / W) * 4;
            uint8_t *p = px + ((size_t)y * pw + x) * 4;
            p[0] = q[0]; p[1] = q[1]; p[2] = q[2]; p[3] = 255;
            float t = x / ex;
            if (t > 1) t = 1;
            pcm_put(x, y, P_PAPER, 0.30f + 0.38f * t * t);
        }
    }
    pcm_soft_disc(0, (float)H, 480 * s, P_TEAL, 0.30f);
    pcm_soft_disc(0, 0, 360 * s, P_TEAL, 0.25f);
}

static void bands(int W, int H, float s) {      /* the message wash and the rule over the hint buttons */
    pcm_rect(0, (int)(H - 126 * s), W, (int)(52 * s), P_BRUSH, 0.10f);
    pcm_rect(0, (int)(H - 74 * s), W, 1, P_INK, 0.18f);
}

static void tri(float cx, float cy, float r, int down, Rgb c) {
    for (int j = 0; j < (int)(r * 2); j++) {
        float w = down ? r - j / 2.0f : j / 2.0f;
        for (int i = (int)(cx - w); i <= (int)(cx + w); i++) pcm_put(i, (int)(cy - r) + j, c, 0.7f);
    }
}

static void marker(float bx, float cy, float s, int focus) {
    if (focus) {
        const char *a = g_pcm.swap ? "B" : "A";
        float w = pcm_text_w(PCM_FONT_HEAD, a, 13 * s, 0);
        pcm_disc(bx, cy, 10 * s, C_WHITE, 0);
        pcm_text(PCM_FONT_HEAD, bx - w / 2, (int)(cy + 4.6f * s), a, 13 * s, P_BRUSH, 0);
    } else {
        pcm_disc(bx, cy, 8 * s, P_TRACK, 0);
        pcm_disc(bx, cy, 9 * s, P_MUTE, 1.6f * s);
    }
}

static float hint_btn(float x, int base, float px, int b, const char *what, Rgb disc_c, Rgb mark_c, Rgb text_c, int draw) {
    float r = px * 0.6f, cx = x + r, cy = base - px * 0.33f, gw;
    if (g_pcm.fam == 4) {                                      /* the keyboard: Enter confirms, Esc leaves (menu_read) */
        const char *key = b ? "ESC" : "ENT";
        float kpx = px * 0.5f, kw = pcm_text_w(PCM_FONT_UIB, key, kpx, 1 * px / 20) + px * 0.6f, kh = 2 * r * 0.85f, rr = px * 0.15f;
        gw = kw;
        if (draw) {
            float x0 = x, y0 = cy - kh / 2;
            for (int j = (int)y0 - 1; j <= (int)(y0 + kh) + 1; j++) {
                for (int i = (int)x0 - 1; i <= (int)(x0 + kw) + 1; i++) {
                    float dx = fabsf(i + 0.5f - (x0 + kw / 2)) - (kw / 2 - rr);
                    float dy = fabsf(j + 0.5f - (y0 + kh / 2)) - (kh / 2 - rr);
                    float ox = dx > 0 ? dx : 0, oy = dy > 0 ? dy : 0, in = dx > dy ? dx : dy;
                    float d = sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - rr;
                    float a = 0.5f - d;
                    if (a > 0) pcm_put(i, j, disc_c, a > 1 ? 1 : a);
                }
            }
            float lw = pcm_text_w(PCM_FONT_UIB, key, kpx, 1 * px / 20);
            pcm_text(PCM_FONT_UIB, x0 + (kw - lw) / 2, (int)(cy + kpx * 0.36f), key, kpx, mark_c, 1 * px / 20);
        }
    } else {
        gw = 2 * r;
        if (draw) {
            pcm_disc(cx, cy, r, disc_c, 0);
            if (g_pcm.fam == 2) {                              /* PlayStation: by position Circle acts as A, by letter Cross does */
                int cross = (b == 0) == (g_pcm.letter != 0);
                if (cross) {
                    float L = r * 0.4f, w = px * 0.07f;
                    for (int j = (int)(cy - L - 1); j <= (int)(cy + L + 1); j++) {
                        for (int i = (int)(cx - L - 1); i <= (int)(cx + L + 1); i++) {
                            float dx = i + 0.5f - cx, dy = j + 0.5f - cy;
                            float u = fabsf(dx + dy) * 0.70710678f, v = fabsf(dx - dy) * 0.70710678f;
                            float d1 = u > w ? u - w : 0, e1 = v > L ? v - L : 0;
                            float d2 = v > w ? v - w : 0, e2 = u > L ? u - L : 0;
                            float d = sqrtf(d1 * d1 + e1 * e1), f = sqrtf(d2 * d2 + e2 * e2);
                            if (f < d) d = f;
                            float a = 1 - d;
                            if (a > 0) pcm_put(i, j, mark_c, a > 1 ? 1 : a);
                        }
                    }
                } else {
                    pcm_disc(cx, cy, r * 0.46f, mark_c, px * 0.085f);
                }
            } else {
                const char *letter = pcm_pad_name(b);
                float lw = pcm_text_w(PCM_FONT_UIB, letter, px * 0.72f, 0);
                pcm_text(PCM_FONT_UIB, cx - lw / 2, (int)(cy + px * 0.26f), letter, px * 0.72f, mark_c, 0);
            }
        }
    }
    if (draw) pcm_text(PCM_FONT_HEAD, x + gw + px * 0.4f, base, what, px, text_c, 0);
    return gw + px * 0.4f + pcm_text_w(PCM_FONT_HEAD, what, px, 0);
}

static void draw_pages(float x, float top, float w, float s) {
    for (int t = 0; t < PG_COUNT; t++) g_pcm.tab_y[t] = -1;
    if (g_pcm.page) {
        char ln[6][160];
        int n = pcm_wrap(PCM_FONT_HEAD, ln, 6, "Pick a character and a preset, then a button for each action.", 16 * s, 0.5f * s, w);
        for (int l = 0; l < n; l++) pcm_text(PCM_FONT_HEAD, x, (int)(top + 20 * s + l * 24 * s), ln[l], 16 * s, P_SLATE, 0.5f * s);
        return;
    }
    float th = 44 * s, step = 52 * s;
    g_pcm.tab_h = (int)th;
    for (int t = PG_DISPLAY; t < PG_COUNT; t++) {
        float y = top + (t - PG_DISPLAY) * step, cy = y + th / 2;
        int sel = t == g_pcm.tab, focus = sel && !g_pcm.zone;
        g_pcm.tab_y[t] = (int)y;
        g_pcm.tab_x0[t] = (int)x;
        g_pcm.tab_x1[t] = (int)(x + w);
        if (sel) pcm_brush_bar(x, y, w, th, 1.0f, P_BRUSH, g_pcm.zone ? 0.26f : 1.0f, 7u * (unsigned)t);
        marker(x + 24 * s, cy, s, focus);
        pcm_text(PCM_FONT_HEAD, x + 46 * s, (int)(y + th * 0.66f), pcm_tab_name(t), th * 0.42f, focus ? C_WHITE : P_INK, 1.2f * s);
    }
}

static void draw_panel_words(int W, int H, float s) {
    float edge = pcm_panel_edge(s), band_y = H - 126 * s, top = 190 * s;
    float tab_x = 500 * s, tab_w = 200 * s, rows_x = 740 * s, rows_w = (W - 56 * s) - rows_x;
    int focus_rows = g_pcm.page || g_pcm.zone;                     /* the rows are pale while the focus is on the list of pages */
    float ra = focus_rows ? 1.0f : 0.40f;
    float ttl = 34 * s;
    int ty = (int)(46 * s);
    if (g_pcm.page) pcm_text(PCM_FONT_HEAD, tab_x, ty - (int)(14 * s), "PC Settings  \xE2\x80\xBA  Controls", 14 * s, P_SLATE, 2 * s);
    pcm_text(PCM_FONT_HEAD, tab_x, ty + (int)(ttl * 0.78f), g_pcm.page ? "Controls" : "PC Settings", ttl, P_INK, 1.5f * s);
    pcm_text(PCM_FONT_HEAD, tab_x, ty + (int)(ttl * 1.05f + 22 * s), g_pcm.page ? "Each character keeps a layout." : "The game waits while this is open.", 15 * s, P_SLATE, 1 * s);
    draw_pages(tab_x, top, tab_w, s);

    int shown[PCM_NROW], nshow = 0;
    for (int i = 0; i < PCM_NROW; i++) {
        g_pcm.row_y[i] = -1;
        if (pcm_row_on(i)) shown[nshow++] = i;
    }
    float rowh = 44 * s;
    int vis = (int)((band_y - 36 * s - top) / rowh), pos = 0;
    if (vis < 3) vis = 3;
    for (int k = 0; k < nshow; k++) if (shown[k] == g_pcm.sel) pos = k;
    if (g_pcm.scroll > pos) g_pcm.scroll = pos;
    if (pos >= g_pcm.scroll + vis) g_pcm.scroll = pos - vis + 1;
    if (g_pcm.scroll > nshow - vis) g_pcm.scroll = nshow - vis;
    if (g_pcm.scroll < 0) g_pcm.scroll = 0;
    int last = g_pcm.scroll + vis < nshow ? g_pcm.scroll + vis : nshow;
    float rpx = rowh * 0.40f, vpx = rowh * 0.38f;
    g_pcm.row_h = (int)rowh;
    int y = (int)top;
    for (int k = g_pcm.scroll; k < last; k++) {
        int i = shown[k], sel = i == g_pcm.sel && focus_rows;
        g_pcm.row_y[i] = y;
        float left = rows_x, width = rows_w, vx1 = left + width - 20 * s, vx0 = vx1 - 170 * s;
        g_pcm.val_x0[i] = (int)vx0;
        g_pcm.val_x1[i] = (int)vx1;
        g_pcm.row_x0[i] = (int)left;
        g_pcm.row_x1[i] = (int)(left + width);
        int base = y + (int)(rowh * 0.66f);
        float cy = y + rowh / 2;
        if (sel) pcm_brush_bar(left, y + rowh * 0.06f, width, rowh * 0.88f, 1.0f, P_BRUSH, 1, 31u + (unsigned)i);
        else pcm_hgrad_a((int)left, y + (int)rowh - 1, (int)width, 1, P_INK, P_INK, 0.16f * ra, 0);
        marker(left + 24 * s, cy, s, sel);
        Rgb tc = g_pcm.lock_why[i] ? P_MUTE : sel ? C_WHITE : P_INK;
        pcm_text_a(PCM_FONT_HEAD, left + 46 * s, base, pcm_row_label(i), rpx, tc, 0.5f * s, ra);
        const char *v = pcm_val_name(i);
        float vw = pcm_text_w(PCM_FONT_HEAD, v, vpx, 0);
        Rgb vc = g_pcm.lock_why[i] ? P_MUTE : sel ? C_WHITE : P_SLATE;
        pcm_text_a(PCM_FONT_HEAD, (vx0 + vx1) / 2 - vw / 2, base, v, vpx, vc, 0, ra);
        if (!g_pcm.lock_why[i]) {
            pcm_text_a(PCM_FONT_HEAD, vx0, base, "\xE2\x80\xB9", vpx * 1.25f, vc, 0, (sel ? 1 : 0.6f) * ra);
            pcm_text_a(PCM_FONT_HEAD, vx1 - pcm_text_w(PCM_FONT_HEAD, "\xE2\x80\xBA", vpx * 1.25f, 0), base, "\xE2\x80\xBA", vpx * 1.25f, vc, 0, (sel ? 1 : 0.6f) * ra);
        }
        if (pcm_row_restart(i)) pcm_disc(vx0 - 14 * s, base - rpx * 0.3f, 5 * s, C_RED, 0);
        y += (int)rowh;
    }
    if (g_pcm.scroll > 0) tri(rows_x + rows_w / 2, top - 12 * s, 6 * s, 0, P_MUTE);
    if (last < nshow) tri(rows_x + rows_w / 2, y + 10 * s, 6 * s, 1, P_MUTE);

    char st_txt[160] = "";
    Rgb sc = P_INK;
    int dot = 0;
    const Row *sr = pcm_row(g_pcm.sel);
    if (focus_rows) {
        if (g_pcm.lock_why[g_pcm.sel] == 1) { snprintf(st_txt, sizeof st_txt, "Set by the environment variable %s", sr->env); sc = P_MUTE; }
        else if (g_pcm.lock_why[g_pcm.sel] == 2) { snprintf(st_txt, sizeof st_txt, "Set by profile = low in graphics.ini"); sc = P_MUTE; }
        else if (pcm_row_restart(g_pcm.sel)) {
            snprintf(st_txt, sizeof st_txt, "Saved; applies %s", sr->apply == A_SCALE ? "when this panel closes" : "at the next start");
            dot = 1;
        } else if (g_pcm.cur[g_pcm.sel] != g_pcm.start[g_pcm.sel]) {
            snprintf(st_txt, sizeof st_txt, "Applied and saved");
        }
    }
    if (st_txt[0]) {
        float px = 16 * s, w = pcm_text_w(PCM_FONT_HEAD, st_txt, px, 0.5f * s), xr = rows_x + rows_w - 22 * s;
        int sb = y + (int)(34 * s);
        if (dot) pcm_disc(xr - w - 14 * s, sb - px * 0.3f, 5 * s, C_RED, 0);
        pcm_text(PCM_FONT_HEAD, xr - w, sb, st_txt, px, sc, 0.5f * s);
    }

    bands(W, H, s);
    const char *help = g_pcm.cap >= 0 ? "Press the button for this, on the pad. Esc leaves it as it is." : focus_rows ? sr->help : pcm_tab_help(g_pcm.tab);
    float hpx = 20 * s, hw = pcm_text_w(PCM_FONT_HEAD, help, hpx, 1.5f * s), bx = edge + (band_y + 26 * s) * TAN22 + 60 * s, bw = W - 40 * s - bx;
    if (hw <= bw) {
        pcm_text(PCM_FONT_HEAD, bx + (bw - hw) / 2, (int)(band_y + 26 * s + hpx * 0.35f), help, hpx, P_INK, 1.5f * s);
    } else {
        char ln[3][160];
        int n;
        for (hpx = 17 * s; (n = pcm_wrap(PCM_FONT_HEAD, ln, 3, help, hpx, 1 * s, bw * 0.92f)) > 2 && hpx > 14 * s; hpx -= 0.5f * s) {}
        for (int l = 0; l < n; l++) {
            float w = pcm_text_w(PCM_FONT_HEAD, ln[l], hpx, 1 * s);
            pcm_text(PCM_FONT_HEAD, bx + (bw - w) / 2, (int)(band_y + (n == 1 ? 26 * s : n == 2 ? 17 * s + l * 21 * s : 11 * s + l * 15 * s) + hpx * 0.35f), ln[l], hpx, P_INK, 1 * s);
        }
    }
    int fb = (int)(H - 37 * s + 7 * s);
    float fpx = 20 * s;
    pcm_text(PCM_FONT_HEAD, edge + fb * TAN22 + 70 * s, fb, "F1  \xC2\xB7  Start + Select", 15 * s, P_MUTE, 1 * s);
    const char *ok_txt = focus_rows ? "Change" : "Open";
    const char *close = (g_pcm.page && !g_pcm.direct) || (!g_pcm.page && g_pcm.zone) ? "Back" : "Close";
    float wc = hint_btn(0, fb, fpx, g_pcm.swap ? 1 : 0, ok_txt, P_BRUSH, C_WHITE, P_INK, 0);
    float wb = hint_btn(0, fb, fpx, g_pcm.swap ? 0 : 1, close, P_BRUSH, C_WHITE, P_INK, 0);
    float x = W - 60 * s - wc - 30 * s - wb;
    hint_btn(x, fb, fpx, g_pcm.swap ? 1 : 0, ok_txt, P_BRUSH, C_WHITE, P_INK, 1);
    x += wc + 30 * s;
    g_pcm.close_r[0] = (int)(x - 10 * s);
    g_pcm.close_r[1] = fb - (int)(30 * s);
    g_pcm.close_r[2] = (int)(wb + 20 * s);
    g_pcm.close_r[3] = (int)(44 * s);
    hint_btn(x, fb, fpx, g_pcm.swap ? 0 : 1, close, P_BRUSH, C_WHITE, P_INK, 1);
}

void pcm_draw_panel(int W, int H) {
    float s = pcm_scale_of(W, H);
    pcm_alloc_panel(W, H);
    uint8_t *px = pcm_panel_buf(NULL, NULL);
    if (!px) return;
    g_pcm.rect[0] = 0; g_pcm.rect[1] = 0; g_pcm.rect[2] = W; g_pcm.rect[3] = H;
    if (g_pbg && (g_pbg_w != W || g_pbg_h != H)) { free(g_pbg); g_pbg = NULL; }
    if (g_pbg && g_pbg_ver == g_pcm.ver) {
        memcpy(px, g_pbg, (size_t)W * H * 4);
    } else {
        if (!g_pbg) {
            stage_ground(W, H, s);
            stage_edge(W, H, s, pcm_panel_edge(s));
            g_pbg = malloc((size_t)W * H * 4);
            g_pbg_w = W; g_pbg_h = H;
            if (g_pbg) memcpy(g_pbg, px, (size_t)W * H * 4);
        } else {
            memcpy(px, g_pbg, (size_t)W * H * 4);
        }
        pcm_layer_clear(&g_words);
        pcm_set_layer(&g_words);
        draw_panel_words(W, H, s);
        pcm_set_layer(NULL);
        g_pbg_ver = g_pcm.ver;
    }
    if (g_pcm.gpu) return;                             /* the renderer draws the layers over this ground */
    pcm_layer_over(&g_words);
}

void pcm_draw_hint(int W, int H) {
    float s = (float)W / 1920.0f < (float)H / 1080.0f ? (float)W / 1920.0f : (float)H / 1080.0f;
    if (s < 0.45f) s = 0.45f;
    const char *t1 = "PC Settings", *t2 = "F1  \xC2\xB7  Start + Select";
    float p1 = 24 * s, p2 = 16 * s, w1 = pcm_text_w(PCM_FONT_HEAD, t1, p1, 1 * s), w2 = pcm_text_w(PCM_FONT_HEAD, t2, p2, 1 * s);
    int ph = (int)(84 * s), pw = (int)((w1 > w2 ? w1 : w2) + 90 * s);
    pcm_alloc_panel(pw, ph);
    if (!pcm_panel_buf(NULL, NULL)) return;
    g_pcm.rect[0] = W - pw - (int)(40 * s);
    g_pcm.rect[1] = H - ph - (int)(96 * s);
    g_pcm.rect[2] = pw;
    g_pcm.rect[3] = ph;
    pcm_rect(0, 0, pw, ph, P_PAPER, 1);
    pcm_brush_bar(8 * s, 8 * s, pw - 16 * s, ph - 16 * s, 1.0f, P_BRUSH, 1, 5);
    pcm_text(PCM_FONT_HEAD, 38 * s, (int)(40 * s), t1, p1, C_WHITE, 1 * s);
    pcm_text(PCM_FONT_HEAD, 38 * s, (int)(65 * s), t2, p2, P_PAPER, 1 * s);
}

static int load_thumb_blot(int dx, int dy, int dw, int dh, float s) {
    const char *paths[] = {"src/resources/shaders.bmp", "resources/shaders.bmp", "../src/resources/shaders.bmp"};
    FILE *f = NULL;
    for (size_t i = 0; i < sizeof paths / sizeof paths[0] && !f; i++) f = fopen(paths[i], "rb");
    if (!f) return 0;
    uint8_t hdr[54];
    if (fread(hdr, 1, 54, f) != 54 || hdr[0] != 'B' || hdr[1] != 'M') { fclose(f); return 0; }
    uint32_t off;
    int32_t bw, bh;
    uint16_t bpp;
    memcpy(&off, hdr + 10, 4);
    memcpy(&bw, hdr + 18, 4);
    memcpy(&bh, hdr + 22, 4);
    memcpy(&bpp, hdr + 28, 2);
    if (bw <= 0 || bh <= 0 || bpp != 24) { fclose(f); return 0; }
    uint32_t stride = ((uint32_t)bw * 3 + 3) & ~3u;
    uint8_t *raw = malloc((size_t)stride * bh);
    if (!raw) { fclose(f); return 0; }
    fseek(f, off, SEEK_SET);
    int ok = fread(raw, 1, (size_t)stride * bh, f) == (size_t)stride * bh;
    fclose(f);
    if (!ok) { free(raw); return 0; }
    float scale = fmaxf((float)dw / bw, (float)dh / bh), rad = 46 * s, cx = dx + dw / 2.0f, cy = dy + dh / 2.0f;
    for (int y = dy; y < dy + dh; y++) {
        for (int x = dx; x < dx + dw; x++) {
            float qx = fabsf(x + 0.5f - cx) - (dw / 2.0f - rad), qy = fabsf(y + 0.5f - cy) - (dh / 2.0f - rad);
            float d = hypotf(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - rad;
            float wobble = 7 * s * (pcm_smooth_noise(x / (22 * s), 11) + pcm_smooth_noise(y / (22 * s), 23) - 1);
            float inside = -d - 6 * s - wobble, alpha = pcm_clamp01(inside / (10 * s));
            if (alpha <= 0) continue;
            int sx = (int)((x - dx) / scale + (bw - dw / scale) / 2), sy = (int)((y - dy) / scale + (bh - dh / scale) / 2);
            if (sx < 0) sx = 0;
            if (sx >= bw) sx = bw - 1;
            if (sy < 0) sy = 0;
            if (sy >= bh) sy = bh - 1;
            const uint8_t *sp = raw + (size_t)(bh - 1 - sy) * stride + sx * 3;
            Rgb px = {sp[0], sp[1], sp[2]};
            pcm_put(x, y, pcm_mix(P_INK, px, 0.45f + 0.55f * pcm_clamp01(inside / (24 * s))), alpha);
        }
    }
    free(raw);
    return 1;
}

void pcm_draw_prep(int W, int H) {
    float s = pcm_scale_of(W, H);
    pcm_alloc_panel(W, H);
    uint8_t *px = pcm_panel_buf(NULL, NULL);
    if (!px) return;
    g_pcm.rect[0] = 0; g_pcm.rect[1] = 0; g_pcm.rect[2] = W; g_pcm.rect[3] = H;
    if (g_bg && (g_bg_w != W || g_bg_h != H)) { free(g_bg); g_bg = NULL; }
    if (!g_bg) {
        pcm_paper_ground(W, H, s);
        pcm_paper_grain(W, H);
        load_thumb_blot((int)(W * 0.52f), (int)(H * 0.13f), (int)(W * 0.40f), (int)(H * 0.58f), s);
        pcm_text(PCM_FONT_HEAD, 72 * s, (int)(78 * s), "BAYONETTA ORIGINS", 14 * s, P_SLATE, 3 * s);
        pcm_text(PCM_FONT_HEAD, 72 * s, (int)(190 * s), "Preparing shaders", 58 * s, P_INK, 1 * s);
        pcm_text(PCM_FONT_HEAD, 72 * s, (int)(232 * s), "First start only \xC2\xB7 shaders are cached for the next launch.", 18 * s, P_SLATE, 0.8f * s);
        pcm_text(PCM_FONT_HEAD, 72 * s, (int)(588 * s), "Closing the window keeps what is done.", 15 * s, P_MUTE, 0.8f * s);
        pcm_rect((int)(72 * s), (int)(H - 72 * s), (int)(W - 144 * s), 1, P_TRACK, 1);
        pcm_text(PCM_FONT_HEAD, W - 72 * s - pcm_text_w(PCM_FONT_HEAD, g_pcm.prep.info, 15 * s, 1 * s), (int)(H - 30 * s), g_pcm.prep.info, 15 * s, P_INK2, 1 * s);
        g_bg = malloc((size_t)W * H * 4);
        g_bg_w = W; g_bg_h = H;
        if (g_bg) memcpy(g_bg, px, (size_t)W * H * 4);
    } else {
        memcpy(px, g_bg, (size_t)W * H * 4);
    }
    char t[64];
    float big = 96 * s, x = 72 * s;
    int pb = (int)(480 * s);
    snprintf(t, sizeof t, "%d", g_pcm.prep.pct);
    x = pcm_text(PCM_FONT_HEAD, x, pb, t, big, P_INK, 0);
    x = pcm_text(PCM_FONT_HEAD, x + 2 * s, pb, "%", 38 * s, P_SLATE, 0) + 20 * s;
    if (g_pcm.prep.reading) snprintf(t, sizeof t, "reading shader archives...");
    else snprintf(t, sizeof t, "%lld of %lld stages", g_pcm.prep.done, g_pcm.prep.total);
    pcm_text(PCM_FONT_HEAD, x, pb - (int)(30 * s), t, 18 * s, P_INK2, 1 * s);
    if (g_pcm.prep.eta >= 0) snprintf(t, sizeof t, "about %d:%02d left", g_pcm.prep.eta / 60, g_pcm.prep.eta % 60);
    else snprintf(t, sizeof t, "estimating time left...");
    pcm_text(PCM_FONT_HEAD, x, pb, t, 18 * s, P_INK2, 1 * s);
    pcm_brush_bar(72 * s, 520 * s, 560 * s, 16 * s, 1.0f, P_TRACK, 0.8f, 41);
    float f = g_pcm.prep.pct / 100.0f;
    if (f > 0.005f) pcm_brush_bar(72 * s, 520 * s, 560 * s, 16 * s, f < 0.06f ? 0.06f : f, P_BRUSH, 1, 41);
}
