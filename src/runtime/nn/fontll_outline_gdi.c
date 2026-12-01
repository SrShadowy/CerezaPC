/* nn::fontll glyph outlines from Windows GDI: the font file is handed to GDI (AddFontMemResourceEx), checked to be the
 * face GDI really selects, and GetGlyphOutline gives its unhinted Bezier outlines, flattened here into a Path.
 * shortcut: on Linux the GDI calls are the failing stubs of posix/win32_absent.h, so every glyph map is blank there
 * (metrics and advances still come from fontll_sfnt.c). Cereza does not import ScalableFontEngine; for a game that does,
 * add an outline back end of its own for Linux (stb_truetype is in third_party/). */
#include "fontll_internal.h"

CRITICAL_SECTION fontll_lock;                     /* GDI, the font list and the engine table */
static HDC g_dc;
static const MAT2 identity = {{0, 1}, {0, 0}, {0, 0}, {0, 1}};

void fontll_init(void) {
    InitializeCriticalSection(&fontll_lock);
    g_dc = CreateCompatibleDC(NULL);
}

static double fx(FIXED v) { return v.value + v.fract / 65536.0; }

/* Makes GDI able to draw from this font file; verifies that the face GDI selects really is this file. */
int fontll_gdi_prepare(FontData *f) {             /* callers hold fontll_lock */
    if (f->gdi) return f->gdi > 0;
    DWORD installed = 0;
    f->gdi = -1;
    if (!f->face[0] || !AddFontMemResourceEx(f->data, f->size, NULL, &installed)) { printf("nn::fontll: font \"%s\" REJECTED BY GDI: its glyphs will be blank\n", f->name); return 0; }
    f->hfont = CreateFontW(-f->upem, 0, 0, 0, FW_DONTCARE, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, f->face);
    if (!f->hfont) return 0;
    SelectObject(g_dc, f->hfont);
    WCHAR got[LF_FACESIZE];
    uint8_t head[54];
    GetTextFaceW(g_dc, LF_FACESIZE, got);
    DWORD n = GetFontData(g_dc, 0x64616568 /* "head" */, 0, head, sizeof head);
    int same = n == sizeof head && !memcmp(head, f->head, sizeof head) && !lstrcmpiW(got, f->face);
    if (!same) { printf("nn::fontll: font \"%s\": GDI selected another font (\"%ls\"): its glyphs will be blank\n", f->name, got); return 0; }
    f->gdi = 1;
    return 1;
}

/* Appends the outline of a glyph, transformed by the 16.16 matrix m / unitsPerEm, as polylines (y up). */
void fontll_glyph_path(FontData *f, uint32_t glyph, const int32_t *m, Path *path) {
    static uint8_t *buf;
    static DWORD cap;
    GLYPHMETRICS gm;
    EnterCriticalSection(&fontll_lock);
    if (fontll_gdi_prepare(f)) {
        SelectObject(g_dc, f->hfont);
        const UINT fmt = GGO_BEZIER | GGO_UNHINTED | GGO_GLYPH_INDEX;
        DWORD size = GetGlyphOutlineW(g_dc, glyph, fmt, &gm, 0, NULL, &identity);
        if (size != GDI_ERROR && size) {
            if (size > cap) { cap = size + 4096; buf = realloc(buf, cap); }
            size = GetGlyphOutlineW(g_dc, glyph, fmt, &gm, size, buf, &identity);
        }
        if (size != GDI_ERROR && size) {
            double a = m[0] / 65536.0 / f->upem, b = m[1] / 65536.0 / f->upem, c2 = m[2] / 65536.0 / f->upem, d = m[3] / 65536.0 / f->upem;
            double pixels = fabs(a) > fabs(d) ? fabs(a) : fabs(d);
#define TX(px, py) ((px) * a + (py) * b)
#define TY(px, py) ((px) * c2 + (py) * d)
            for (DWORD at = 0; at + sizeof(TTPOLYGONHEADER) <= size;) {
                const TTPOLYGONHEADER *ph = (const TTPOLYGONHEADER *)(buf + at);
                DWORD end = at + ph->cb;
                if (ph->cb < sizeof *ph || end > size) break;
                double x0 = fx(ph->pfxStart.x), y0 = fx(ph->pfxStart.y);
                fontll_path_point(path, TX(x0, y0), TY(x0, y0));
                for (at += sizeof *ph; at + 4 <= end;) {
                    const TTPOLYCURVE *pc = (const TTPOLYCURVE *)(buf + at);
                    int n = pc->cpfx;
                    if (pc->wType == TT_PRIM_LINE) {
                        for (int i = 0; i < n; i++) { x0 = fx(pc->apfx[i].x); y0 = fx(pc->apfx[i].y); fontll_path_point(path, TX(x0, y0), TY(x0, y0)); }
                    } else if (pc->wType == TT_PRIM_CSPLINE) {
                        for (int i = 0; i + 2 < n; i += 3) {
                            double x1 = fx(pc->apfx[i].x), y1 = fx(pc->apfx[i].y), x2 = fx(pc->apfx[i + 1].x), y2 = fx(pc->apfx[i + 1].y);
                            double x3 = fx(pc->apfx[i + 2].x), y3 = fx(pc->apfx[i + 2].y);
                            double len = (fabs(x1 - x0) + fabs(y1 - y0) + fabs(x2 - x1) + fabs(y2 - y1) + fabs(x3 - x2) + fabs(y3 - y2)) * pixels;
                            int steps = 2 + (int)(len / 3.0);
                            if (steps > 32) steps = 32;
                            for (int k = 1; k <= steps; k++) {
                                double t = (double)k / steps, u = 1 - t;
                                double px = u * u * u * x0 + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x3;
                                double py = u * u * u * y0 + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y3;
                                fontll_path_point(path, TX(px, py), TY(px, py));
                            }
                            x0 = x3; y0 = y3;
                        }
                    } else {                      /* TT_PRIM_QSPLINE: control points with implied on-curve midpoints */
                        for (int i = 0; i + 1 < n; i++) {
                            double x1 = fx(pc->apfx[i].x), y1 = fx(pc->apfx[i].y), x2 = fx(pc->apfx[i + 1].x), y2 = fx(pc->apfx[i + 1].y);
                            if (i + 2 < n) { x2 = (x1 + x2) / 2; y2 = (y1 + y2) / 2; }
                            double len = (fabs(x1 - x0) + fabs(y1 - y0) + fabs(x2 - x1) + fabs(y2 - y1)) * pixels;
                            int steps = 2 + (int)(len / 3.0);
                            if (steps > 32) steps = 32;
                            for (int k = 1; k <= steps; k++) {
                                double t = (double)k / steps, u = 1 - t, px = u * u * x0 + 2 * u * t * x1 + t * t * x2, py = u * u * y0 + 2 * u * t * y1 + t * t * y2;
                                fontll_path_point(path, TX(px, py), TY(px, py));
                            }
                            x0 = x2; y0 = y2;
                        }
                    }
                    at += 4 + (DWORD)n * sizeof(POINTFX);
                }
                fontll_path_close(path);
                at = end;
            }
#undef TX
#undef TY
        }
    }
    LeaveCriticalSection(&fontll_lock);
}
