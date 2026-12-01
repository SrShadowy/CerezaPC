/* nn::fontll font files: the table directory (TrueType collections too), the cmap subtable SetFont selects, character
 * -> glyph mapping, name strings, hmtx advances, the list of distinct font files every engine shares (WT_FONTDUMP),
 * and the Metrics structure. Contract and layouts: fontll_internal.h, nnfontll.c. */
#include "fontll_internal.h"

static FontData g_fontdata[MAX_FONTDATA];
static int g_fontdata_count;

static const uint8_t *table(const FontData *f, const char *tag, uint32_t *len) {
    int n = (int)be16(f->dir + 4);
    for (int i = 0; i < n; i++) {
        const uint8_t *rec = f->dir + 12 + i * 16;
        if (!memcmp(rec, tag, 4) && be32(rec + 8) < f->size) { if (len) *len = be32(rec + 12); return f->data + be32(rec + 8); }
    }
    if (len) *len = 0;
    return NULL;
}

/* Size of the whole font file, from its table directories (LoadFont is not told the size). */
static uint32_t file_size(const uint8_t *data) {
    uint32_t end = 0, faces = 1;
    int collection = !memcmp(data, "ttcf", 4);
    if (collection) faces = be32(data + 8);
    for (uint32_t k = 0; k < faces; k++) {
        const uint8_t *dir = collection ? data + be32(data + 12 + k * 4) : data;
        int n = (int)be16(dir + 4);
        if ((uint32_t)(dir - data) + 12 + n * 16 > end) end = (uint32_t)(dir - data) + 12 + n * 16;
        for (int i = 0; i < n; i++) {
            uint32_t e = be32(dir + 12 + i * 16 + 8) + be32(dir + 12 + i * 16 + 12);
            if (e > end) end = e;
        }
    }
    return (end + 3) & ~3u;
}

/* A string of the name table as ASCII (Windows platform, English preferred). */
static int name_string(const FontData *f, int id, char *out, int room, WCHAR *wide, int wroom) {
    const uint8_t *name = f->nametab, *best = NULL;
    if (room) out[0] = 0;
    if (wide && wroom) wide[0] = 0;
    if (!name) return 0;
    int n = (int)be16(name + 2);
    const uint8_t *strings = name + be16(name + 4);
    for (int i = 0; i < n; i++) {
        const uint8_t *rec = name + 6 + i * 12;
        if (be16(rec) == 3 && (int)be16(rec + 6) == id && (!best || be16(rec + 4) == 0x409)) best = rec;
    }
    if (!best) return 0;
    int len = (int)be16(best + 8) / 2, k = 0;
    for (int i = 0; i < len; i++) {
        unsigned ch = be16(strings + be16(best + 10) + i * 2);
        if (wide && i < wroom - 1) { wide[i] = (WCHAR)ch; wide[i + 1] = 0; }
        if (k < room - 1) out[k++] = ch >= 32 && ch < 127 ? (char)ch : '?';
    }
    if (room) out[k] = 0;
    return len;
}

/* The cmap subtable SetFont selects: Windows UCS-4 (3, 10), else Windows BMP (3, 1), else any Unicode one. */
static void pick_cmap(FontData *f) {
    f->sub = NULL;
    if (!f->cmap) return;
    int n = (int)be16(f->cmap + 2), best = -1;
    for (int i = 0; i < n; i++) {
        const uint8_t *rec = f->cmap + 4 + i * 8;
        int plat = (int)be16(rec), enc = (int)be16(rec + 2), score = plat == 3 && enc == 10 ? 3 : plat == 3 && enc == 1 ? 2 : plat == 0 ? 1 : 0;
        int fmt = (int)be16(f->cmap + be32(rec + 4));
        if (fmt != 4 && fmt != 12 && fmt != 6 && fmt != 0) continue;
        if (score > best) { best = score; f->sub = f->cmap + be32(rec + 4); f->sub_format = fmt; }
    }
}

/* FSS_map_char: character code -> glyph index, 0 when the font has no glyph for it. */
uint32_t fontll_map_char(const FontData *f, uint32_t code) {
    const uint8_t *s = f->sub;
    if (!s) return 0;
    if (f->sub_format == 12) {
        uint32_t lo = 0, hi = be32(s + 12);
        while (lo < hi) {
            uint32_t mid = (lo + hi) / 2;
            const uint8_t *g = s + 16 + mid * 12;
            if (code < be32(g)) hi = mid;
            else if (code > be32(g + 4)) lo = mid + 1;
            else { uint32_t id = be32(g + 8) + (code - be32(g)); return id < (uint32_t)f->glyphs ? id : 0; }
        }
        return 0;
    }
    if (f->sub_format == 4) {
        if (code > 0xffff) return 0;
        uint32_t segs = be16(s + 6) / 2, lo = 0, hi = segs;
        const uint8_t *end = s + 14, *start = end + segs * 2 + 2, *delta = start + segs * 2, *range = delta + segs * 2;
        while (lo < hi) { uint32_t mid = (lo + hi) / 2; if (be16(end + mid * 2) < code) lo = mid + 1; else hi = mid; }
        if (lo == segs || be16(start + lo * 2) > code) return 0;
        uint32_t ro = be16(range + lo * 2), id;
        if (!ro) id = (code + be16(delta + lo * 2)) & 0xffff;
        else {
            id = be16(range + lo * 2 + ro + (code - be16(start + lo * 2)) * 2);
            if (id) id = (id + be16(delta + lo * 2)) & 0xffff;
        }
        return id < (uint32_t)f->glyphs ? id : 0;
    }
    if (f->sub_format == 6) {
        uint32_t first = be16(s + 6), count = be16(s + 8);
        return code >= first && code < first + count ? be16(s + 10 + (code - first) * 2) : 0;
    }
    return code < 256 ? s[6 + code] : 0;
}

int fontll_advance_units(const FontData *f, uint32_t glyph) {
    if (!f->hmtx || !f->hmetrics) return 0;
    if (glyph >= (uint32_t)f->hmetrics) glyph = (uint32_t)f->hmetrics - 1;
    return (int)be16(f->hmtx + glyph * 4);
}

/* Finds or registers the font file at `data` (callers hold fontll_lock). */
FontData *fontll_font_data(const uint8_t *data, uint32_t index) {
    uint32_t size = file_size(data), hash = 2166136261u;
    for (uint32_t i = 0; i < size; i++) hash = (hash ^ data[i]) * 16777619u;
    for (int i = 0; i < g_fontdata_count; i++)
        if (g_fontdata[i].size == size && g_fontdata[i].hash == hash && g_fontdata[i].face_index == index) return &g_fontdata[i];
    if (g_fontdata_count == MAX_FONTDATA) return NULL;
    FontData *f = &g_fontdata[g_fontdata_count];
    memset(f, 0, sizeof *f);
    f->data = malloc(size + 16);
    if (!f->data) return NULL;
    memcpy(f->data, data, size);
    f->size = size;
    f->hash = hash;
    f->face_index = index;
    f->dir = !memcmp(data, "ttcf", 4) ? f->data + be32(f->data + 12 + index * 4) : f->data;
    f->head = table(f, "head", NULL);
    f->hhea = table(f, "hhea", NULL);
    f->os2 = table(f, "OS/2", NULL);
    f->hmtx = table(f, "hmtx", NULL);
    f->cmap = table(f, "cmap", &f->cmap_len);
    f->kern = table(f, "kern", &f->kern_len);
    f->gpos = table(f, "GPOS", &f->gpos_len);
    f->nametab = table(f, "name", NULL);
    f->cff = table(f, "CFF ", NULL) != NULL;
    const uint8_t *maxp = table(f, "maxp", NULL);
    if (!f->head || !f->hhea || !maxp) { free(f->data); return NULL; }
    f->upem = (int)be16(f->head + 18);
    f->glyphs = (int)be16(maxp + 4);
    f->hmetrics = (int)be16(f->hhea + 34);
    pick_cmap(f);
    char family[41];
    name_string(f, 1, family, sizeof family, f->face, LF_FACESIZE);
    int n = 0;
    for (; family[n]; n++) f->name[n] = family[n] > 32 && family[n] != '?' ? family[n] : '_';
    if (!n) n = snprintf(f->name, sizeof f->name, "font");
    for (int i = 0, dup = 0; i < g_fontdata_count; i++)          /* same family name, different bytes */
        if (!strncmp(g_fontdata[i].name, f->name, (size_t)n) && (g_fontdata[i].name[n] == 0 || g_fontdata[i].name[n] == '~'))
            snprintf(f->name + n, sizeof f->name - (size_t)n, "~%d", ++dup);
    g_fontdata_count++;
    printf("nn::fontll: font \"%s\": %u bytes, %s, %d units per em, %d glyphs, cmap format %d%s%s\n", f->name, size, f->cff ? "CFF outlines" : "TrueType outlines",
           f->upem, f->glyphs, f->sub ? f->sub_format : -1, f->kern ? ", kern table" : "", f->gpos ? ", GPOS table" : "");
    const char *dump = getenv("WT_FONTDUMP");
    if (dump) {
        char path[MAX_PATH];
        snprintf(path, sizeof path, "%s\\%s.%s", dump, f->name, f->cff ? "otf" : "ttf");
        FILE *out = fopen(path, "wb");
        if (out) { fwrite(f->data, 1, size, out); fclose(out); }
    }
    return f;
}

int fontll_fill_metrics(Engine *e, uint8_t *m) {
    FontData *f = fontll_current(e);
    memset(m, 0, METRICS_SIZE);
    if (!f) return ERR_NO_FONT;
    put16(m, f->upem);
    put16(m + 2, (int)be16(f->head + 44));
    if (f->os2) {
        put16(m + 4, (int)be16(f->os2 + 74));
        put16(m + 6, (int)be16(f->os2 + 76));
        put16(m + 8, s16(f->os2 + 68));
        put16(m + 0xa, s16(f->os2 + 70));
        put16(m + 0xc, (int)be16(f->os2 + 62));
        put16(m + 0xe, s16(f->os2 + 72));
        put16(m + 0x16, (int)be16(f->os2 + 8));
    }
    put16(m + 0x10, s16(f->hhea + 4));
    put16(m + 0x12, s16(f->hhea + 6));
    put16(m + 0x14, s16(f->hhea + 8));
    for (int i = 0; i < 4; i++) put16(m + 0x18 + i * 2, s16(f->head + 36 + i * 2));
    put16(m + 0x20, f->cff ? 0x80 : 1);
    if (f->cmap) {
        int n = (int)be16(f->cmap + 2);
        if (n > 20) n = 20;
        put16(m + 0x22, n);
        for (int i = 0; i < n; i++) { put16(m + 0x24 + i * 8, (int)be16(f->cmap + 4 + i * 8)); put16(m + 0x26 + i * 8, (int)be16(f->cmap + 6 + i * 8)); }
    }
    name_string(f, 1, (char *)m + 0xcc, 50, NULL, 0);
    name_string(f, 4, (char *)m + 0xfe, 50, NULL, 0);
    name_string(f, 0, (char *)m + 0x130, 0x800, NULL, 0);
    put16(m + 0x930, f->upem);
    put32(m + 0x934, f->glyphs);
    return 0;
}
