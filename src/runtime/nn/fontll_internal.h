/* nn::fontll::ScalableFontEngine: contract between its modules (included only by them and tests/fontll/fonttest.c).
 *   nnfontll.c            orchestrator: the guest's ScalableFontEngine calls, the engine table, WT_FONTLOG
 *   fontll_sfnt.c         font files: tables, cmap, names, hmtx advances, the font list, Metrics
 *   fontll_raster.c       glyph maps: flattened path -> exact-area coverage, outline effect, GlyphMap layout
 *   fontll_outline_gdi.c  glyph outlines from Windows GDI (GetGlyphOutline), the lock and the DC
 * None of the modules but nnfontll.c needs the runtime: the offline test links them on their own. */
#ifndef FONTLL_INTERNAL_H
#define FONTLL_INTERNAL_H

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <windows.h>

#define MAX_ENGINES 256
#define MAX_FONTS 32
#define MAX_FONTDATA 64
#define METRICS_SIZE 0x93c
#define GLYPH_HEADER 0x28

#define ERR_NO_FONT 0x131                         /* iType's codes where known */
#define ERR_FONT_NOT_FOUND 0x12e
#define ERR_BAD_OUTLINE_WIDTH 0x266
#define ERR_BAD_FLAG 0x264

#define FLAG_OUTLINED_FILLED 0x40u
#define FLAG_OUTLINED_UNFILLED 0x80u

/* One distinct font file (shared by every engine that loads the same bytes). */
typedef struct {
    uint8_t *data;                                /* our own copy */
    const uint8_t *dir;                           /* table directory of the chosen face */
    uint32_t size, hash, face_index;
    WCHAR face[LF_FACESIZE];
    char name[50];
    int upem, glyphs, hmetrics, cff;
    const uint8_t *head, *hhea, *os2, *hmtx, *cmap, *sub, *kern, *gpos, *nametab;
    uint32_t kern_len, gpos_len, cmap_len;
    int sub_format;
    HFONT hfont;
    int gdi;                                      /* 0 not tried, 1 usable, -1 unusable */
} FontData;

typedef struct { FontData *fd; char name[50]; } Font;

typedef struct {
    uint64_t key;                                 /* guest address of the engine object */
    uint64_t work;
    Font fonts[MAX_FONTS];
    int count, current, error;
    int32_t scale[4];
    uint32_t flags;
    int outline, bold;
} Engine;

typedef struct { double x, y; } Pt;
typedef struct { Pt *p; int n, cap; int *end; int contours, ccap; } Path;       /* flattened contours */

/* big-endian font data in, little-endian guest structures out */
static inline uint32_t be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static inline uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static inline int16_t s16(const uint8_t *p) { return (int16_t)be16(p); }
static inline void put16(uint8_t *p, int v) { uint16_t x = (uint16_t)v; memcpy(p, &x, 2); }
static inline void put32(uint8_t *p, int32_t v) { memcpy(p, &v, 4); }
static inline FontData *fontll_current(Engine *e) { return e->current >= 0 ? e->fonts[e->current].fd : NULL; }

/* fontll_sfnt.c */
FontData *fontll_font_data(const uint8_t *data, uint32_t index);      /* callers hold fontll_lock */
uint32_t fontll_map_char(const FontData *f, uint32_t code);           /* 0 = no glyph */
int fontll_advance_units(const FontData *f, uint32_t glyph);
int fontll_fill_metrics(Engine *e, uint8_t *m);                       /* METRICS_SIZE bytes; the error */

/* fontll_raster.c */
void fontll_path_point(Path *path, double x, double y);
void fontll_path_close(Path *path);
int32_t fontll_advance_fixed(const Engine *e, const FontData *f, uint32_t glyph);    /* 16.16 pixels */
uint8_t *fontll_make_glyphmap(Engine *e, uint32_t code, unsigned type);         /* malloc; NULL only without memory */

/* fontll_outline_gdi.c */
extern CRITICAL_SECTION fontll_lock;              /* GDI, the font list and the engine table */
void fontll_init(void);
int fontll_gdi_prepare(FontData *f);              /* callers hold fontll_lock; 1 = GDI draws this very file */
void fontll_glyph_path(FontData *f, uint32_t glyph, const int32_t *m, Path *path);

#endif
