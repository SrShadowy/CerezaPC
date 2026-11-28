#include "pcmenu_internal.h"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "third_party/stb_truetype.h"

static const unsigned char k_font_head[] = {               /* Marcellus (SIL OFL 1.1, third_party/OFL-Marcellus.txt): titles */
#embed "third_party/Marcellus-pcmenu.ttf"
};
static const unsigned char k_font_ui[] = {                 /* Source Sans 3 Regular and SemiBold (SIL OFL 1.1, third_party/OFL-SourceSans3.txt) */
#embed "third_party/SourceSans3-pcmenu.ttf"
};
static const unsigned char k_font_uib[] = {
#embed "third_party/SourceSans3-SemiBold-pcmenu.ttf"
};

const Rgb C_WHITE = {255, 255, 255}, C_RED = {62, 80, 212};
const Rgb P_PAPER = {223, 228, 233}, P_PAPER_LO = {213, 217, 224}, P_INK = {80, 79, 91}, P_INK2 = {97, 96, 112};
const Rgb P_MUTE = {144, 143, 154}, P_SLATE = {127, 104, 88}, P_BRUSH = {126, 101, 81}, P_TEAL = {174, 184, 139};
const Rgb P_TEAL_D = {150, 154, 95}, P_TRACK = {198, 201, 211};

static stbtt_fontinfo g_f_head, g_f_ui, g_f_uib;          /* Marcellus (titles); Source Sans 3 Regular and SemiBold */
static uint8_t *g_px;                                      /* the panel */
static int g_pw, g_ph;
static Layer *g_to;

static const stbtt_fontinfo *font_ptr(int id) {
    return id == PCM_FONT_HEAD ? &g_f_head : id == PCM_FONT_UIB ? &g_f_uib : &g_f_ui;
}

int pcm_fonts_init(void) {
    return stbtt_InitFont(&g_f_head, k_font_head, stbtt_GetFontOffsetForIndex(k_font_head, 0)) &&
           stbtt_InitFont(&g_f_ui, k_font_ui, stbtt_GetFontOffsetForIndex(k_font_ui, 0)) &&
           stbtt_InitFont(&g_f_uib, k_font_uib, stbtt_GetFontOffsetForIndex(k_font_uib, 0));
}

int pcm_fonts_ready(void) { return g_f_ui.data != NULL; }

void pcm_alloc_panel(int pw, int ph) {
    if (pw * ph != g_pw * g_ph) {
        free(g_px);
        g_px = malloc((size_t)pw * ph * 4);
    }
    g_pw = pw;
    g_ph = ph;
}

uint8_t *pcm_panel_buf(int *pw, int *ph) {
    if (pw) *pw = g_pw;
    if (ph) *ph = g_ph;
    return g_px;
}

void pcm_set_layer(Layer *l) { g_to = l; }

void pcm_layer_clear(Layer *l) {
    if (!l->px || l->n != g_pw * g_ph) {
        free(l->px);
        l->px = calloc((size_t)g_pw * g_ph, 4);
        l->n = g_pw * g_ph;
    } else {
        memset(l->px, 0, (size_t)g_pw * g_ph * 4);
    }
    l->x0 = g_pw;
    l->y0 = g_ph;
    l->x1 = l->y1 = 0;
}

void pcm_layer_over(const Layer *l) {
    if (!l->px) return;
    for (int j = l->y0; j < l->y1; j++) {
        for (int i = l->x0; i < l->x1; i++) {
            const uint8_t *q = l->px + ((size_t)j * g_pw + i) * 4;
            if (!q[3]) continue;
            uint8_t *p = g_px + ((size_t)j * g_pw + i) * 4;
            float k = 1 - q[3] / 255.0f;
            p[0] = (uint8_t)(p[0] * k + q[0] + 0.5f);
            p[1] = (uint8_t)(p[1] * k + q[1] + 0.5f);
            p[2] = (uint8_t)(p[2] * k + q[2] + 0.5f);
        }
    }
}

static void layer_blend(int x, int y, float b, float g, float r, float a) {   /* a premultiplied source over the layer */
    Layer *l = g_to;
    uint8_t *p = l->px + ((size_t)y * g_pw + x) * 4;
    float k = 1 - a;
    p[0] = (uint8_t)(p[0] * k + b + 0.5f);
    p[1] = (uint8_t)(p[1] * k + g + 0.5f);
    p[2] = (uint8_t)(p[2] * k + r + 0.5f);
    p[3] = (uint8_t)(p[3] * k + a * 255 + 0.5f);
    if (x < l->x0) l->x0 = x;
    if (y < l->y0) l->y0 = y;
    if (x + 1 > l->x1) l->x1 = x + 1;
    if (y + 1 > l->y1) l->y1 = y + 1;
}

void pcm_put(int x, int y, Rgb c, float a) {
    if (x < 0 || y < 0 || x >= g_pw || y >= g_ph || a <= 0) return;
    if (g_to) {
        if (a > 1) a = 1;
        layer_blend(x, y, c.b * a, c.g * a, c.r * a, a);
        return;
    }
    uint8_t *p = g_px + ((size_t)y * g_pw + x) * 4;
    if (a >= 1) { p[0] = c.b; p[1] = c.g; p[2] = c.r; p[3] = 255; return; }
    p[0] = (uint8_t)(p[0] + (c.b - p[0]) * a);
    p[1] = (uint8_t)(p[1] + (c.g - p[1]) * a);
    p[2] = (uint8_t)(p[2] + (c.r - p[2]) * a);
}

Rgb pcm_mix(Rgb a, Rgb b, float t) {
    Rgb c = {
        (uint8_t)(a.b + (b.b - a.b) * t),
        (uint8_t)(a.g + (b.g - a.g) * t),
        (uint8_t)(a.r + (b.r - a.r) * t)
    };
    return c;
}

void pcm_rect(int x, int y, int w, int h, Rgb c, float a) {
    for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) pcm_put(i, j, c, a);
}

void pcm_hgrad_a(int x, int y, int w, int h, Rgb a, Rgb b, float a0, float a1) {      /* a gradient with the alpha fading too */
    for (int i = 0; i < w; i++) {
        float t = (float)i / (w > 1 ? w - 1 : 1);
        pcm_rect(x + i, y, 1, h, pcm_mix(a, b, t), a0 + (a1 - a0) * t);
    }
}

void pcm_disc(float cx, float cy, float r, Rgb c, float ring) {      /* ring > 0: only the outline */
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++) {
        for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
            float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
            float a = r - d + 0.5f;
            if (ring > 0) {
                float b = d - (r - ring) + 0.5f;
                if (b < a) a = b;
            }
            pcm_put(x, y, c, a > 1 ? 1 : a);
        }
    }
}

void pcm_soft_disc(float cx, float cy, float r, Rgb c, float a) {     /* a glow: c fading out from the centre */
    for (int y = (int)(cy - r); y <= (int)(cy + r); y++) {
        for (int x = (int)(cx - r); x <= (int)(cx + r); x++) {
            float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy)) / r;
            if (d < 1) pcm_put(x, y, c, a * (1 - d) * (1 - d));
        }
    }
}

static float hash01(unsigned n) {
    n ^= n >> 16; n *= 0x7feb352dU; n ^= n >> 15; n *= 0x846ca68bU; n ^= n >> 16;
    return (n & 0xFFFFFF) / 16777216.0f;
}

float pcm_smooth_noise(float x, unsigned seed) {      /* 1D value noise, 0 .. 1 */
    int i = (int)floorf(x);
    float f = x - i;
    f = f * f * (3 - 2 * f);
    return hash01((unsigned)i * 2654435761u + seed) * (1 - f) + hash01((unsigned)(i + 1) * 2654435761u + seed) * f;
}

float pcm_clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void dot(float cx, float cy, float r, Rgb c, float a) {
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++) {
        for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
            float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
            pcm_put(x, y, c, pcm_clamp01(r - d + 0.5f) * a);
        }
    }
}

static void leaf(float bx, float by, float len, float deg, Rgb c, float a) {      /* a pointed leaf from its base along deg */
    float rad = deg * 3.14159265f / 180, co = cosf(rad), si = sinf(rad);
    for (int y = (int)(by - len); y <= (int)(by + len); y++) {
        for (int x = (int)(bx - len); x <= (int)(bx + len); x++) {
            float dx = x + 0.5f - bx, dy = y + 0.5f - by, u = dx * co + dy * si, v = -dx * si + dy * co;
            if (u < 0 || u > len) continue;
            float half = 0.23f * len * sinf(3.14159265f * u / len);
            pcm_put(x, y, c, pcm_clamp01(half - fabsf(v) + 0.5f) * a);
        }
    }
}

static void vine(float x, float y, float deg, float len, float s, unsigned seed) {      /* a curving stem with leaves on both sides */
    float ang = deg * 3.14159265f / 180, step = 14 * s;
    for (int i = 0; i * step < len; i++) {
        ang += (hash01(seed + i * 7u) * 23 - 9) * 3.14159265f / 180;
        float nx = x + cosf(ang) * step, ny = y + sinf(ang) * step;
        for (int k = 0; k < 4; k++) dot(x + (nx - x) * k / 4, y + (ny - y) * k / 4, 2.0f * s, P_TEAL_D, 0.42f);
        x = nx; y = ny;
        if (i < 2) continue;
        float side = (i & 1) ? 1.0f : -1.0f, size = (16 + hash01(seed + i * 13u) * 14) * s;
        leaf(x, y, size, ang * 180 / 3.14159265f + side * (40 + hash01(seed + i * 17u) * 40),
             (i & 1) ? P_TEAL : P_TEAL_D, 0.35f + hash01(seed + i * 19u) * 0.25f);
    }
}

void pcm_paper_ground(int W, int H, float s) {      /* parchment, watercolour fog in the corners, foliage, a fine grain */
    for (int y = 0; y < H; y++) pcm_rect(0, y, W, 1, pcm_mix(P_PAPER, P_PAPER_LO, (float)y / H), 1);
    pcm_soft_disc(0, 0, 420 * s, P_TEAL, 0.50f);
    pcm_soft_disc(0, (float)H, 520 * s, P_TEAL, 0.55f);
    pcm_soft_disc((float)W, 0, 380 * s, P_TEAL, 0.40f);
    pcm_soft_disc((float)W, (float)H, 460 * s, (Rgb){156, 165, 185}, 0.40f);
    vine(-10 * s, H - 20 * s, -28, 250 * s, s, 301);
    vine(40 * s, H + 10 * s, -62, 150 * s, s, 407);
    vine(W + 10 * s, 30 * s, 160, 280 * s, s, 509);
    vine(330 * s, -10 * s, 70, 80 * s, s, 613);
}

void pcm_paper_grain(int W, int H) {      /* a fine grain over everything drawn so far */
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) pcm_put(x, y, P_INK, (hash01((unsigned)(y * W + x)) - 0.35f) * 0.035f);
    }
}

/* a ragged brush stroke from (x, y), w wide at most (frac of it filled), h tall: wobbling edges, a rounded, rougher tip */
void pcm_brush_bar(float x, float y, float w, float h, float frac, Rgb c, float a, unsigned seed) {
    float wf = w * frac, r = h / 2, cy = y + r;
    for (int i = 0; i < (int)wf; i++) {
        float half = r + (pcm_smooth_noise(i / 18.0f, seed) - 0.5f) * 0.22f * h;
        if (i < r) half *= sqrtf(1 - (r - i) / r * (r - i) / r);
        if (wf > 2 * r && i > wf - r) {
            half *= sqrtf(1 - (i - (wf - r)) / r * (i - (wf - r)) / r) * (0.85f + 0.3f * pcm_smooth_noise(i / 4.0f, seed + 5u));
        }
        for (int j = (int)floorf(cy - half); j <= (int)ceilf(cy + half); j++) {
            pcm_put((int)x + i, j, c, pcm_clamp01(fminf(j + 1 - (cy - half), cy + half - j)) * a);
        }
    }
}

static int utf8(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    int c = *p++;
    if (c >= 0xF0) { c = (c & 7) << 18 | (p[0] & 63) << 12 | (p[1] & 63) << 6 | (p[2] & 63); p += 3; }
    else if (c >= 0xE0) { c = (c & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63); p += 2; }
    else if (c >= 0xC0) { c = (c & 31) << 6 | (p[0] & 63); p += 1; }
    *s = (const char *)p;
    return c;
}

float pcm_text_w(int font_id, const char *s, float px, float track) {
    const stbtt_fontinfo *f = font_ptr(font_id);
    float sc = stbtt_ScaleForPixelHeight(f, px), w = 0;
    int prev = 0, adv, lsb;
    while (*s) {
        int c = utf8(&s);
        if (prev) w += sc * stbtt_GetCodepointKernAdvance(f, prev, c);
        stbtt_GetCodepointHMetrics(f, c, &adv, &lsb);
        w += adv * sc + track;
        prev = c;
    }
    return w - (prev ? track : 0);
}

float pcm_text_a(int font_id, float x, int base, const char *s, float px, Rgb col, float track, float alpha) {
    static uint8_t buf[256 * 256];
    const stbtt_fontinfo *f = font_ptr(font_id);
    float sc = stbtt_ScaleForPixelHeight(f, px);
    int prev = 0, adv, lsb;
    while (*s) {
        int c = utf8(&s), x0, y0, x1, y1;
        if (prev) x += sc * stbtt_GetCodepointKernAdvance(f, prev, c);
        float fx = x - floorf(x);
        stbtt_GetCodepointBitmapBoxSubpixel(f, c, sc, sc, fx, 0, &x0, &y0, &x1, &y1);
        int w = x1 - x0, h = y1 - y0;
        if (w > 0 && h > 0 && w <= 256 && h <= 256) {
            stbtt_MakeCodepointBitmapSubpixel(f, buf, w, h, w, sc, sc, fx, 0, c);
            for (int j = 0; j < h; j++) {
                for (int i = 0; i < w; i++) {
                    if (buf[j * w + i]) pcm_put((int)floorf(x) + x0 + i, base + y0 + j, col, buf[j * w + i] / 255.0f * alpha);
                }
            }
        }
        stbtt_GetCodepointHMetrics(f, c, &adv, &lsb);
        x += adv * sc + track;
        prev = c;
    }
    return x;
}

float pcm_text(int font_id, float x, int base, const char *s, float px, Rgb col, float track) {
    return pcm_text_a(font_id, x, base, s, px, col, track, 1);
}

int pcm_wrap(int font_id, char lines[][160], int maxl, const char *s, float px, float track, float width) {
    int n = 0;
    while (*s && n < maxl) {
        char line[160] = "";
        const char *best = s;
        for (const char *p = s; ; p++) {
            if (*p == ' ' || !*p) {
                char t[160];
                size_t len = (size_t)(p - s) < sizeof t - 1 ? (size_t)(p - s) : sizeof t - 1;
                memcpy(t, s, len);
                t[len] = 0;
                if (pcm_text_w(font_id, t, px, track) > width && best != s) break;
                memcpy(line, t, len + 1);
                best = p;
                if (!*p) break;
            }
        }
        snprintf(lines[n++], 160, "%s", line);
        s = *best ? best + 1 : best;
    }
    return n;
}
