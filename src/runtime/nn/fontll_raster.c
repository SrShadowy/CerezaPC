/* nn::fontll glyph maps: a glyph's flattened outline scan-converted with exact area coverage (as iType's make_graymap
 * places it), iType's outline effect, and the GlyphMap the guest receives. Contract and layouts: fontll_internal.h,
 * nnfontll.c. */
#include "fontll_internal.h"

void fontll_path_point(Path *path, double x, double y) {
    if (path->n == path->cap) { path->cap = path->cap ? path->cap * 2 : 256; path->p = realloc(path->p, (size_t)path->cap * sizeof(Pt)); }
    path->p[path->n].x = x;
    path->p[path->n++].y = y;
}
void fontll_path_close(Path *path) {
    if (path->contours == path->ccap) { path->ccap = path->ccap ? path->ccap * 2 : 16; path->end = realloc(path->end, (size_t)path->ccap * sizeof(int)); }
    path->end[path->contours++] = path->n;
}

static void cover_line(float *acc, int w, int h, double x0, double y0, double x1, double y1) {
    if (y0 == y1) return;
    double dir = 1;
    if (y0 > y1) { double t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dir = -1; }
    double dxdy = (x1 - x0) / (y1 - y0), x = x0;
    int ya = (int)floor(y0), yb = (int)ceil(y1);
    if (ya < 0) { x -= y0 * dxdy; ya = 0; y0 = 0; }
    if (yb > h) yb = h;
    for (int y = ya; y < yb; y++) {
        float *row = acc + (size_t)y * (size_t)(w + 2);
        double top = y > y0 ? y : y0, bottom = y + 1 < y1 ? y + 1 : y1, dy = bottom - top;
        if (dy <= 0) continue;
        double xn = x + dxdy * dy, d = dy * dir;
        double xa = x < xn ? x : xn, xb = x < xn ? xn : x;
        if (xa < 0) xa = 0;
        if (xb > w) xb = w;
        if (xb < xa) xb = xa;
        double fa = floor(xa), cb = ceil(xb);
        int ia = (int)fa, ib = (int)cb;
        if (ib <= ia + 1) {
            double mid = 0.5 * (xa + xb) - fa;
            row[ia] += (float)(d - d * mid);
            row[ia + 1] += (float)(d * mid);
        } else {
            double s = 1.0 / (xb - xa), fa0 = xa - fa, a0 = 0.5 * s * (1 - fa0) * (1 - fa0), fb1 = xb - cb + 1, am = 0.5 * s * fb1 * fb1;
            row[ia] += (float)(d * a0);
            if (ib == ia + 2) row[ia + 1] += (float)(d * (1 - a0 - am));
            else {
                double a1 = s * (1.5 - fa0);
                row[ia + 1] += (float)(d * (a1 - a0));
                for (int xi = ia + 2; xi < ib - 1; xi++) row[xi] += (float)(d * s);
                double a2 = a1 + (ib - ia - 3) * s;
                row[ib - 1] += (float)(d * (1 - a2 - am));
            }
            row[ib] += (float)(d * am);
        }
        x = xn;
    }
}

typedef struct { int lo_x, hi_y, w, h; uint8_t *bits; } Gray;

/* Coverage map of a path: lo_x = floor(xMin), top row = ceil(yMax) - 1, as iType's make_graymap. */
static void rasterise(const Path *path, Gray *g) {
    memset(g, 0, sizeof *g);
    if (!path->n) return;
    double xmin = path->p[0].x, xmax = xmin, ymin = path->p[0].y, ymax = ymin;
    for (int i = 1; i < path->n; i++) {
        if (path->p[i].x < xmin) xmin = path->p[i].x;
        if (path->p[i].x > xmax) xmax = path->p[i].x;
        if (path->p[i].y < ymin) ymin = path->p[i].y;
        if (path->p[i].y > ymax) ymax = path->p[i].y;
    }
    int left = (int)floor(xmin), top = (int)ceil(ymax), w = (int)ceil(xmax) - left, h = top - (int)floor(ymin);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return;
    float *acc = calloc((size_t)(w + 2) * (size_t)h, sizeof(float));
    g->bits = malloc((size_t)w * (size_t)h);
    if (!acc || !g->bits) { free(acc); free(g->bits); g->bits = NULL; return; }
    for (int k = 0, from = 0; k < path->contours; from = path->end[k++]) {
        int to = path->end[k];
        for (int i = from; i < to; i++) {
            const Pt *p = &path->p[i], *q = &path->p[i + 1 < to ? i + 1 : from];
            cover_line(acc, w, h, p->x - left, top - p->y, q->x - left, top - q->y);
        }
    }
    for (int y = 0; y < h; y++) {
        double sum = 0;
        for (int x = 0; x < w; x++) {
            sum += acc[(size_t)y * (size_t)(w + 2) + (size_t)x];
            double v = fabs(sum);
            g->bits[y * w + x] = (uint8_t)(v >= 1 ? 255 : (int)(v * 255.0 + 0.5));
        }
    }
    free(acc);
    g->lo_x = left;
    g->hi_y = top - 1;
    g->w = w;
    g->h = h;
}

/* iType's outline_graymap for 8-bit maps (see the header comment). */
static void outline_effect(Gray *g, int n, int unfilled) {
    if (!g->w || !g->h || n < 1) return;
    int pad = n + 1, w = g->w + 2 * pad, h = g->h + 2 * pad;
    uint8_t *buf = calloc((size_t)w, (size_t)h), *tmp = malloc((size_t)w * (size_t)h);
    if (!buf || !tmp) { free(buf); free(tmp); return; }
    for (int y = 0; y < g->h; y++) memcpy(buf + (size_t)(y + pad) * (size_t)w + pad, g->bits + y * g->w, (size_t)g->w);
    for (int pass = n; pass > 0; pass--) {
        memcpy(tmp, buf, (size_t)w * (size_t)h);
        for (int y = 1; y < h - 1; y++) {
            const uint8_t *up = tmp + (size_t)(y - 1) * (size_t)w, *cur = up + w, *down = cur + w;
            uint8_t *out = buf + (size_t)y * (size_t)w;
            for (int x = 1; x < w - 1; x++) {
                if (cur[x]) { out[x] = 255; continue; }
                uint8_t m = up[x];
                if (down[x] > m) m = down[x];
                if (cur[x - 1] > m) m = cur[x - 1];
                if (cur[x + 1] > m) m = cur[x + 1];
                if (!(pass & 1)) {
                    if (up[x - 1] > m) m = up[x - 1];
                    if (up[x + 1] > m) m = up[x + 1];
                    if (down[x - 1] > m) m = down[x - 1];
                    if (down[x + 1] > m) m = down[x + 1];
                }
                out[x] = m;
            }
        }
    }
    if (unfilled)
        for (int y = 0; y < g->h; y++)
            for (int x = 0; x < g->w; x++) buf[(size_t)(y + pad) * (size_t)w + (size_t)(x + pad)] -= g->bits[y * g->w + x];
    free(tmp);
    free(g->bits);
    g->bits = buf;
    g->w = w;
    g->h = h;
    g->lo_x -= pad;
    g->hi_y += pad;
}

int32_t fontll_advance_fixed(const Engine *e, const FontData *f, uint32_t glyph) {      /* 16.16 pixels */
    return (int32_t)(((int64_t)fontll_advance_units(f, glyph) * e->scale[0] + f->upem / 2) / f->upem);
}

/* Builds a glyph map (malloc) for a character; never NULL unless memory runs out. */
uint8_t *fontll_make_glyphmap(Engine *e, uint32_t code, unsigned type) {
    FontData *f = fontll_current(e);
    Gray g;
    Path path;
    int32_t dx = 0;
    memset(&g, 0, sizeof g);
    memset(&path, 0, sizeof path);
    if (f) {
        uint32_t glyph = fontll_map_char(f, code);
        dx = fontll_advance_fixed(e, f, glyph);
        fontll_glyph_path(f, glyph, e->scale, &path);
        rasterise(&path, &g);
        free(path.p);
        free(path.end);
        if (e->flags & (FLAG_OUTLINED_FILLED | FLAG_OUTLINED_UNFILLED)) outline_effect(&g, e->outline, (e->flags & FLAG_OUTLINED_UNFILLED) != 0);
    }
    size_t size = GLYPH_HEADER + (size_t)g.w * (size_t)g.h + 7;
    uint8_t *map = calloc(1, size + 8);
    if (map) {
        put32(map + 8, g.bits ? (int32_t)size : GLYPH_HEADER);
        put16(map + 0xc, g.lo_x);
        put16(map + 0xe, g.hi_y);
        put16(map + 0x10, (dx + 0x8000) >> 16);
        put32(map + 0x14, dx);
        put16(map + 0x1c, g.w);
        put16(map + 0x1e, g.h);
        put16(map + 0x20, g.w);
        put16(map + 0x24, 8);
        put16(map + 0x26, (int)type);
        if (g.bits) memcpy(map + GLYPH_HEADER, g.bits, (size_t)g.w * (size_t)g.h);
    }
    free(g.bits);
    return map;
}
