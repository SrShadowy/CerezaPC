/* Offline test of nn::fontll's font engine (Windows / mingw + wine; it was nnfontll.c's FONTLL_TEST mode):
 *   x86_64-w64-mingw32-gcc -Isrc/runtime/nn tests/fontll/fonttest.c src/runtime/nn/fontll_sfnt.c \
 *       src/runtime/nn/fontll_raster.c src/runtime/nn/fontll_outline_gdi.c -o fonttest.exe -lgdi32 -lm
 * fonttest <font file> <pixels> <text or U+hex ...> [outline n] [pgm prefix]: metrics, advances, glyph maps as text.
 * Not in tests/ itself: build_game.py links every .c file of tests/ into the runtime, and this has a main(). */
#include "fontll_internal.h"

static const MAT2 identity = {{0, 1}, {0, 0}, {0, 0}, {0, 1}};

int main(int argc, char **argv) {
    if (argc < 4) { printf("usage: fonttest <font> <pixels> <text|U+xxxx> [outline width] [pgm prefix]\n"); return 1; }
    fontll_init();
    HDC dc = CreateCompatibleDC(NULL);              /* GDI's own answers, to compare with ours */
    FILE *in = fopen(argv[1], "rb");
    if (!in) return 1;
    fseek(in, 0, SEEK_END);
    long size = ftell(in);
    fseek(in, 0, SEEK_SET);
    uint8_t *data = malloc((size_t)size + 16);
    fread(data, 1, (size_t)size, in);
    fclose(in);
    static Engine e;
    e.fonts[0].fd = fontll_font_data(data, 0);
    if (!e.fonts[0].fd) { printf("not a font\n"); return 1; }
    FontData *f = e.fonts[0].fd;
    e.count = 1;
    e.current = 0;
    e.scale[0] = e.scale[3] = atoi(argv[2]) << 16;
    e.outline = argc > 4 ? atoi(argv[4]) : 0;
    static uint8_t m[METRICS_SIZE];
    fontll_fill_metrics(&e, m);
    int16_t v[16];
    memcpy(v, m, 32);
    printf("metrics: upem %u macStyle %x win %d %d typo %d %d %d hhea %d %d %d bbox %d %d %d %d family \"%s\" name \"%s\"\n", (uint16_t)v[0], (uint16_t)v[1], v[2], v[3], v[4], v[5],
           v[7], v[8], v[9], v[10], v[12], v[13], v[14], v[15], (char *)m + 0xcc, (char *)m + 0xfe);
    uint32_t codes[256];
    int n = 0;
    if (!strncmp(argv[3], "U+", 2)) codes[n++] = (uint32_t)strtoul(argv[3] + 2, NULL, 16);
    else for (const char *p = argv[3]; *p && n < 256; p++) codes[n++] = (uint8_t)*p;
    for (int i = 0; i < n; i++) {
        uint32_t glyph = fontll_map_char(f, codes[i]);
        GLYPHMETRICS gm;
        memset(&gm, 0, sizeof gm);
        fontll_gdi_prepare(f);
        SelectObject(dc, f->hfont);
        GetGlyphOutlineW(dc, glyph, GGO_METRICS | GGO_GLYPH_INDEX, &gm, 0, NULL, &identity);
        WCHAR ch = (WCHAR)codes[i];
        WORD gi = 0xffff;
        GetGlyphIndicesW(dc, &ch, 1, &gi, GGI_MARK_NONEXISTING_GLYPHS);
        printf("U+%04X glyph %u (GDI says %u)  hmtx advance %d units (GDI at em size: %d) = %.4f px -> i_dx %d", codes[i], glyph, gi, fontll_advance_units(f, glyph), gm.gmCellIncX,
               fontll_advance_fixed(&e, f, glyph) / 65536.0, (fontll_advance_fixed(&e, f, glyph) + 0x8000) >> 16);
        printf("\n");
        for (int pass = 0; pass < (e.outline ? 3 : 1); pass++) {
            e.flags = pass == 1 ? FLAG_OUTLINED_FILLED : pass == 2 ? FLAG_OUTLINED_UNFILLED : 0;
            uint8_t *map = fontll_make_glyphmap(&e, codes[i], 8);
            int16_t g[4];
            memcpy(g, map + 0xc, 4); memcpy(g + 2, map + 0x1c, 4);
            printf("  %s: %dx%d lo_x %d hi_y %d\n", pass == 1 ? "outlined filled" : pass == 2 ? "outlined unfilled" : "plain", g[2], g[3], g[0], g[1]);
            if (argc > 5) {
                char path[260];
                snprintf(path, sizeof path, "%s_%04x_%d.pgm", argv[5], codes[i], pass);
                FILE *out = fopen(path, "wb");
                fprintf(out, "P5\n%d %d\n255\n", g[2] ? g[2] : 1, g[3] ? g[3] : 1);
                fwrite(map + GLYPH_HEADER, 1, g[2] && g[3] ? (size_t)(g[2] * g[3]) : 1, out);
                fclose(out);
            } else if (g[2] <= 100)
                for (int y = 0; y < g[3]; y++) { printf("    "); for (int x = 0; x < g[2]; x++) putchar(" .:-=+*#%@"[map[GLYPH_HEADER + y * g[2] + x] * 9 / 255]); putchar('\n'); }
            free(map);
        }
    }
    return 0;
}
