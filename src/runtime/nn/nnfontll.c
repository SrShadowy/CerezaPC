/* nn::fontll::ScalableFontEngine: the SDK's scalable-font rasteriser (a wrapper around Monotype iType).
 *
 * What the real one does was read from the SDK module itself (binaries/13.0.4/sdk.elf has symbols; the
 * wrappers at 0x19cfa0..0x19db50 tail-call FSS_ / FS_ functions of iType). Facts used here, with the SDK address
 * they were read at:
 *
 *   LoadFont(nameOut, data, index, nameLen) -> FSS_load_font(state, NULL, data, index, nameLen, nameOut).
 *     The name is a property of the font: the game loads every font into several engines (one for plotting,
 *     one per worker thread) and keeps ONE name per font, written by whichever engine loaded it last.
 *   SetFont(name)        -> FSS_set_font, then FSS_set_cmap(3, 10) and, if that fails, (3, 1)      (0x19d990)
 *   CheckGlyphExist(c)   -> FSS_map_char(c) != 0, i.e. the cmap has a glyph index for c            (0x19da00)
 *   SetScale(a, b, c, d) -> FSS_set_scale: 2x2 matrix in 16.16, a and d = pixels per em
 *   SetBoldWeight(v)     -> FS_set_bold_pct(v), 16.16, 0..1.0                                      (0x1a18d0)
 *   SetOutlineWidth(n)   -> FS_set_outline_width, 1..10, error 0x266 otherwise                     (0x1a1910)
 *   SetFlags(e)          -> FS_set_flags(table[e]), table at 0xa3b3ec = { clear effects, 0x80, 0x40 }:
 *                           0 = no effect, 1 = outlined unfilled (the ring only), 2 = outlined filled
 *   SetAutoHint(b)       -> FS_set_flags(b ? 0x1000000 : ~0x1000000)
 *   GetError()           -> error of the last call (state + 0x48), 0 = none
 *   GetAdvance(&idx, &idy, &dx, &dy, code, type) -> FSS_get_advance: dx, dy = advance in 16.16 pixels,
 *                           idx = (dx + 0x8000) >> 16 (0x1a6398); returns the error (0xc9 = out of memory)
 *   AcquireGlyphmap(code, type) -> FSS_get_glyphmap; type 8 = 8-bit gray map (the only one the game asks for)
 *
 * Metrics (0x93c bytes, filled at 0x1a47b0; font units):
 *   +0 u16 unitsPerEm, +2 u16 head.macStyle, +4 s16 OS/2 winAscent, +6 winDescent, +8 typoAscender,
 *   +0xa typoDescender, +0xc fsSelection, +0xe typoLineGap, +0x10 hhea ascender, +0x12 descender,
 *   +0x14 lineGap, +0x16 OS/2 fsType, +0x18 s16 head xMin, +0x1a yMin, +0x1c xMax, +0x1e yMax,
 *   +0x20 u16 font type flags, +0x22 u16 number of cmap subtables (at most 20), +0x24 + 8n { u16 platform,
 *   u16 encoding }, +0xc4 u32 fonts in collection, +0xc8 u32 index in collection, +0xcc char[50] family,
 *   +0xfe char[50] font name, +0x130 char[0x800] copyright, +0x930 u16 metricsResolution (= unitsPerEm),
 *   +0x934 u32 numGlyphs, +0x938 u32 0.
 *   The game (0x710007ea1c) reads +4, +6, +0x1a, +0x1e and divides them by +0x930.
 *
 * GlyphMap (make_graymap 0x1c3e30):
 *   +0 pointer (cache entry, 0 here), +8 s32 size, +0xc s16 lo_x = floor(xMin), +0xe s16 hi_y = ceil(yMax) - 1
 *   (pixel coordinates of the left column and of the TOP ROW, y up), +0x10 s16 i_dx, +0x12 s16 i_dy,
 *   +0x14 s32 dx (16.16), +0x18 s32 dy, +0x1c s16 width, +0x1e s16 height, +0x20 s16 bytes per line (= width
 *   for 8 bits), +0x22 u8 embedded, +0x24 s16 bitsPerPixel, +0x26 u16 type, +0x28 bits: one byte of coverage
 *   0..255 per pixel, top row first. A glyph without contours has width = height = 0 and size 0x28.
 *
 * Outline effect (outline_graymap 0x1af6b0): the map grows by n + 1 pixels on every side (lo_x -= n + 1,
 *   hi_y += n + 1), then n dilation passes: a pixel that is non-zero becomes 255, any other takes the
 *   maximum of its neighbours (8 neighbours when the remaining pass count is even, 4 when odd). "Unfilled"
 *   then subtracts the original glyph. The game plots a bordered glyph as filled - unfilled / 2
 *   (0x710007ffd0): 255 inside, about 128 on the border.
 *
 * OtfKerningTable (InitializeOtfKerningTable 0x19d1e0, allocated with the caller's allocator):
 *   +0 s32 count, +8 entries, +0x10 float 1 / unitsPerEm; entry = { u16 glyph1, u16 glyph2 (0xffff = single
 *   adjustment), s16 xAdvance, s16 xPlacement }, sorted. Pairs come from GPOS feature "kern" (lookup type 2,
 *   first value record only), singles from "palt" (lookup type 1); script latn, kana or DFLT.
 *   AcquireOtfKerning(table, c1, c2, size) = floor((single1.adv - single1.plc + single2.plc + pair.adv)
 *   / unitsPerEm * size + 0.5); First = single.plc, Last = single.adv - single.plc, scaled the same way.
 *
 * What is NOT the real thing: the outlines come from Windows GDI (GetGlyphOutline, unhinted Bezier outlines
 * at one font unit per pixel, glyph indices from our own cmap lookup) and are scan-converted here with exact
 * area coverage. iType's own hinting / grid fitting, its bold algorithm and its exact fixed-point rounding
 * are not reproduced: advances are advanceWidth * pixels / unitsPerEm rounded to 16.16.
 *
 * Debug: WT_FONTLOG=<n> prints the first n calls of every kind; WT_FONTDUMP=<dir> writes each distinct
 * font file as <dir>/<name>.ttf.
 *
 * This file holds the guest-facing calls; the work is in fontll_sfnt.c, fontll_raster.c and fontll_outline_gdi.c
 * (fontll_internal.h). Offline test of those three: tests/fontll/fonttest.c. */
#include "fontll_internal.h"
#include "runtime.h"
#include "hostrt.h"

#define ENGINE_MAGIC 0x6c6c746e6f666e6eULL        /* stored in the guest object so the engine is found without a search */

static Engine g_engines[MAX_ENGINES];

static int g_log = -1;
static volatile LONG g_counts[16];
enum { L_CHECK, L_SETFONT, L_SCALE, L_ADVANCE, L_GLYPH, L_METRICS, L_BOLD, L_OUTLINE, L_FLAGS, L_KERN, L_OTF, L_LOAD };
static int flog(int what) {                       /* WT_FONTLOG=<n>: log the first n calls of each kind */
    if (g_log < 0) { const char *v = getenv("WT_FONTLOG"); g_log = v ? atoi(v) : 0; }
    return g_log > 0 && InterlockedIncrement(&g_counts[what]) <= g_log;
}

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define A4 (c->x[4])
#define A5 (c->x[5])
#define A6 (c->x[6])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define HOST(a) ((uint8_t *)(uintptr_t)(a))

static Engine *engine(uint64_t key) {
    uint64_t slot, magic;
    memcpy(&slot, HOST(key), 8);
    memcpy(&magic, HOST(key) + 8, 8);
    if (magic == ENGINE_MAGIC && slot < MAX_ENGINES && g_engines[slot].key == key) return &g_engines[slot];
    EnterCriticalSection(&fontll_lock);
    Engine *e = NULL;
    for (int i = 0; i < MAX_ENGINES && !e; i++) if (g_engines[i].key == key) e = &g_engines[i];
    for (int i = 0; i < MAX_ENGINES && !e; i++) if (!g_engines[i].key) {
        e = &g_engines[i];
        memset(e, 0, sizeof *e);
        e->key = key;
        e->current = -1;
        e->scale[0] = e->scale[3] = 32 << 16;
        e->outline = 1;
    }
    LeaveCriticalSection(&fontll_lock);
    if (!e) { printf("nn::fontll: more than %d engines\n", MAX_ENGINES); report_and_exit(3); }
    slot = (uint64_t)(e - g_engines);
    magic = ENGINE_MAGIC;
    memcpy(HOST(key), &slot, 8);
    memcpy(HOST(key) + 8, &magic, 8);
    return e;
}

static void fe_ctor(Ctx *c) {
    uint64_t self = A0;
    memset(HOST(self), 0, 0xb8);
    EnterCriticalSection(&fontll_lock);
    for (int i = 0; i < MAX_ENGINES; i++) if (g_engines[i].key == self) g_engines[i].key = 0;      /* a new object at a reused address */
    LeaveCriticalSection(&fontll_lock);
    engine(self);
    RET(self);
}
static void fe_Initialize(Ctx *c) { Engine *e = engine(A0); e->work = A1; e->error = 0; memcpy(HOST(A0) + 0xb0, &e->work, 8); RET(0); }
static void fe_Finalize(Ctx *c) { Engine *e = engine(A0); uint64_t self = A0; EnterCriticalSection(&fontll_lock); e->key = 0; LeaveCriticalSection(&fontll_lock); memset(HOST(self), 0, 16); RET(0); }

/* (char *nameOut, const void *data, uint faceIndex, uint nameBufferLength) -> error */
static void fe_LoadFont(Ctx *c) {
    const uint8_t *data = HOST(A2);
    Engine *e = engine(A0);
    char *out = (char *)HOST(A1);
    size_t room = (size_t)(uint32_t)A4;
    if (!A2) { e->error = ERR_FONT_NOT_FOUND; RET(e->error); return; }
    if (e->count == MAX_FONTS) { printf("nn::fontll: more than %d fonts in one engine\n", MAX_FONTS); report_and_exit(3); }
    EnterCriticalSection(&fontll_lock);
    FontData *fd = fontll_font_data(data, (uint32_t)A3);
    LeaveCriticalSection(&fontll_lock);
    if (!fd) { printf("nn::fontll: LoadFont: not a usable font file at %p\n", (void *)data); e->error = ERR_FONT_NOT_FOUND; RET(e->error); return; }
    Font *f = &e->fonts[e->count];
    f->fd = fd;
    snprintf(f->name, sizeof f->name, "%s", fd->name);
    if (room > 0 && room < sizeof f->name) f->name[room - 1] = 0;
    if (flog(L_LOAD)) printf("fontll: LoadFont engine %llx data %p face %u -> \"%s\"\n", (unsigned long long)A0, (void *)data, (unsigned)A3, f->name);
    e->count++;
    if (out) { if (room == 0 || room > sizeof f->name) room = sizeof f->name; memcpy(out, f->name, room - 1); out[room - 1] = 0; }
    e->error = 0;
    RET(0);
}

static void fe_SetFont(Ctx *c) {
    const char *name = (const char *)HOST(A1);
    Engine *e = engine(A0);
    int found = -1;
    for (int i = 0; i < e->count; i++) if (!strcmp(e->fonts[i].name, name)) { found = i; break; }
    if (flog(L_SETFONT)) printf("fontll: SetFont engine %llx \"%s\" -> %d\n", (unsigned long long)A0, name, found);
    if (found < 0) { e->error = ERR_FONT_NOT_FOUND; RET(e->error); return; }
    e->current = found;
    e->error = 0;
    RET(0);
}

static void fe_SetScale(Ctx *c) {
    Engine *e = engine(A0);
    if (flog(L_SCALE)) printf("fontll: SetScale engine %llx %x %x %x %x\n", (unsigned long long)A0, (unsigned)A1, (unsigned)A2, (unsigned)A3, (unsigned)A4);
    e->scale[0] = (int32_t)A1;
    e->scale[1] = (int32_t)A2;
    e->scale[2] = (int32_t)A3;
    e->scale[3] = (int32_t)A4;
    e->error = fontll_current(e) ? 0 : ERR_NO_FONT;
    RET(e->error);
}


static void fe_SetOutlineWidth(Ctx *c) {
    Engine *e = engine(A0);
    unsigned n = (unsigned)A1 & 0xffff;
    if (flog(L_OUTLINE)) printf("fontll: SetOutlineWidth engine %llx %u\n", (unsigned long long)A0, n);
    if (n < 1 || n > 10) { e->error = ERR_BAD_OUTLINE_WIDTH; RET(e->error); return; }
    e->outline = (int)n;
    e->error = 0;
    RET(0);
}

static void fe_SetFlags(Ctx *c) {                 /* Flags: 0 no effect, 1 outlined unfilled, 2 outlined filled */
    Engine *e = engine(A0);
    unsigned v = (unsigned)A1;
    if (flog(L_FLAGS)) printf("fontll: SetFlags engine %llx %u\n", (unsigned long long)A0, v);
    e->error = 0;
    if (v == 0) e->flags = 0;
    else if (v == 1) e->flags = FLAG_OUTLINED_UNFILLED;
    else if (v == 2) e->flags = FLAG_OUTLINED_FILLED;
    else e->error = ERR_BAD_FLAG;
    RET(e->error);
}

static void fe_GetFontMetrics(Ctx *c) {
    Engine *e = engine(A0);
    uint8_t *m = HOST(A1);
    e->error = fontll_fill_metrics(e, m);
    if (flog(L_METRICS)) {
        int16_t v[6];
        memcpy(v, m + 4, 4); memcpy(v + 2, m + 0x18, 8);
        printf("fontll: GetFontMetrics engine %llx font %d \"%s\" -> error %#x, unitsPerEm %u win %d %d bbox %d %d %d %d\n", (unsigned long long)A0, e->current,
               e->current >= 0 ? e->fonts[e->current].name : "", e->error, fontll_current(e) ? (unsigned)fontll_current(e)->upem : 0, v[0], v[1], v[2], v[3], v[4], v[5]);
    }
    RET(e->error);
}

static void fe_CheckGlyphExist(Ctx *c) {
    Engine *e = engine(A0);
    FontData *f = fontll_current(e);
    int yes = f && (fontll_map_char(f, (uint32_t)A1) & 0xffff) != 0;
    e->error = f ? 0 : ERR_NO_FONT;
    if (flog(L_CHECK)) printf("fontll: CheckGlyphExist engine %llx font %d code %x -> %d\n", (unsigned long long)A0, e->current, (unsigned)A1, yes);
    RET(yes);
}


/* (uint code, ushort type) -> GlyphMap *, released with ReleasesGlyph */
static void fe_AcquireGlyphmap(Ctx *c) {
    Engine *e = engine(A0);
    uint8_t *map = fontll_make_glyphmap(e, (uint32_t)A1, (unsigned)A2 & 0xffff);
    e->error = map ? (fontll_current(e) ? 0 : ERR_NO_FONT) : 0xc9;
    if (map && flog(L_GLYPH)) {
        int16_t v[4];
        memcpy(v, map + 0xc, 4); memcpy(v + 2, map + 0x1c, 4);
        printf("fontll: AcquireGlyphmap engine %llx font %d size %d code %x flags %x outline %d -> %dx%d lo_x %d hi_y %d\n", (unsigned long long)A0, e->current,
               e->scale[0] >> 16, (unsigned)A1, e->flags, e->outline, v[2], v[3], v[0], v[1]);
    }
    RET((uint64_t)(uintptr_t)map);
}
static void fe_ReleasesGlyph(Ctx *c) { free(HOST(A1)); engine(A0)->error = 0; RET(0); }




#define F(n) "_ZN2nn6fontll18ScalableFontEngine" n
static const ImportDef fontll_imports[] = {
    {F("C1Ev"), fe_ctor},  {F("10InitializeEPvj"), fe_Initialize}, {F("8FinalizeEv"), fe_Finalize},
    {F("8LoadFontEPcPKvjj"), fe_LoadFont}, {F("7SetFontEPc"), fe_SetFont},
    {F("8SetScaleEiiii"), fe_SetScale},  {F("15SetOutlineWidthEt"), fe_SetOutlineWidth},
    {F("8SetFlagsENS1_5FlagsE"), fe_SetFlags},  {F("14GetFontMetricsEPNS0_7MetricsE"), fe_GetFontMetrics},
    {F("15CheckGlyphExistEj"), fe_CheckGlyphExist},  {F("15AcquireGlyphmapEjt"), fe_AcquireGlyphmap},
    {F("13ReleasesGlyphEPv"), fe_ReleasesGlyph},
};

void register_fontll_imports(void) {
    fontll_init();
    register_imports(fontll_imports, (int)(sizeof fontll_imports / sizeof fontll_imports[0]));
}
