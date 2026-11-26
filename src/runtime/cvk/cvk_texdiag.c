/*
 * CerezaPC cvk — test tool: what the game writes with nvnTextureWriteTexels (glyph caches and other CPU-made texels).
 *   CVK_DUMP_TEXELS=<dir>      each write is listed in <dir>/index.txt (texture, format, region, hash of the rows) and its
 *                              region written as <dir>/<n>_<texture>_<x>_<y>_<w>x<h>_f<format>_<hash>.png
 *   CVK_DUMP_TEXELS_MAX=N      how many writes (default 2000); regions larger than 512 x 512 are listed, not written
 * The hash is FNV-1a of the caller's rows, packed (the same glyph gives the same hash wherever it lands in the atlas).
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cvk_internal.h"

#define PNG_MAX_SIDE 512

static int g_ready, g_max;
static long g_count;
static char g_dir[512];
static FILE *g_index;

static int diag_on(void) {
    if (!g_ready) {
        g_ready = 1;
        const char *d = getenv("CVK_DUMP_TEXELS"), *m = getenv("CVK_DUMP_TEXELS_MAX");
        if (d && *d) {
            snprintf(g_dir, sizeof g_dir, "%s", d);
            g_max = m && *m ? atoi(m) : 2000;
            char path[600];
            snprintf(path, sizeof path, "%s/index.txt", g_dir);
            g_index = fopen(path, "w");
            if (g_index) LOG_I("CVK", "WriteTexels dump: %s (at most %d writes)", g_dir, g_max);
            else LOG_W("CVK", "WriteTexels dump: cannot write %s", path);
        }
    }
    return g_index != NULL && g_count < g_max;
}

static uint64_t fnv(const uint8_t *p, size_t n, uint64_t h) {
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

/* the region as RGBA8: compressed formats decoded, one-channel formats shown as gray */
static int to_rgba(const TexLayout *L, const uint8_t *packed, int w, int h, uint8_t *rgba) {
    int ok = L->bw > 1 || L->bh > 1 ? tex_decode_rgba8(L->format, packed, w, h, rgba) : tex_convert_rgba8(L->format, packed, w, h, rgba);
    if (ok != 0) return 0;                                  /* -1: a format the decoders do not know */
    if (L->bpb == 1 && L->bw == 1) {
        for (int i = 0; i < w * h; i++) rgba[i * 4 + 1] = rgba[i * 4 + 2] = rgba[i * 4];
    }
    return 1;
}

/* cvk_texels.c write_call: rows (blocks) the game hands to WriteTexels for region rg of texture t */
void cvk_texdiag_write(const CvkTex *t, const int32_t *rg, const uint8_t *data, int64_t row_stride) {
    if (!diag_on()) return;
    const TexLayout *L = &t->L;
    int w = rg[3] > 0 ? rg[3] : L->width, h = rg[4] > 0 ? rg[4] : L->height;
    int wb = (w + L->bw - 1) / L->bw, hb = (h + L->bh - 1) / L->bh;
    size_t row = (size_t)wb * (size_t)L->bpb, in_row = row_stride > 0 ? (size_t)row_stride : row;
    uint8_t *packed = malloc(row * (size_t)hb);
    if (!packed) return;
    uint64_t hash = 0xcbf29ce484222325ull;
    for (int y = 0; y < hb; y++) {
        memcpy(packed + (size_t)y * row, data + (size_t)y * in_row, row);
        hash = fnv(packed + (size_t)y * row, row, hash);
    }
    long n = g_count++;
    fprintf(g_index, "%ld tex=%llx fmt=0x%x size=%dx%d region=%d,%d %dx%d bpb=%d hash=%016llx\n", n,
            (unsigned long long)t->addr, L->format, L->width, L->height, rg[0], rg[1], w, h, L->bpb, (unsigned long long)hash);
    fflush(g_index);
    if (w <= PNG_MAX_SIDE && h <= PNG_MAX_SIDE) {
        uint8_t *rgba = malloc((size_t)wb * L->bw * (size_t)hb * L->bh * 4);
        char path[700];
        snprintf(path, sizeof path, "%s/%05ld_%llx_%d_%d_%dx%d_f%02x_%016llx.png", g_dir, n, (unsigned long long)t->addr,
                 rg[0], rg[1], w, h, L->format, (unsigned long long)hash);
        if (rgba && to_rgba(L, packed, w, h, rgba)) tex_write_png(path, rgba, w, h);
        free(rgba);
    }
    free(packed);
}

/* cvk_up.c: the texture was written by the CPU (directly, not through WriteTexels) after its first upload. Its level 0,
 * layer 0 is written as <dir>/reup_<texture>_<n>_<w>x<h>_f<format>.png on the 1st, 2nd, 4th, 8th... re-upload of that
 * texture, so a cache that fills up shows its steps. Larger than REUP_MAX_TEXELS (movie frames): listed only. */
#define REUP_TRACKED 256
#define REUP_MAX_TEXELS (1024 * 1024)
#define FIRST_MAX_TEXELS (512 * 512)                       /* first uploads: glyph caches are 256 x 256 */
static struct { uint64_t addr; long n; } g_reup[REUP_TRACKED];

/* again = 0: the first upload (what the texture holds when it is first drawn, unlike CVK_DUMP_TEX, which takes it when it
 * is registered): written as upload 0 for textures up to FIRST_MAX_TEXELS */
void cvk_texdiag_reupload(const CvkTex *t, int again) {
    if (!diag_on()) return;
    long n = 0;
    if (again) {
        int slot = -1;
        for (int i = 0; i < REUP_TRACKED && slot < 0; i++) {
            if (g_reup[i].addr == t->addr || !g_reup[i].addr) slot = i;
        }
        if (slot < 0) return;                               /* shortcut: 256 textures tracked, enough for one menu visit */
        g_reup[slot].addr = t->addr;
        n = ++g_reup[slot].n;
        if (n & (n - 1)) return;                            /* only powers of two */
    } else if ((long)t->L.lvl_w[0] * t->L.lvl_h[0] > FIRST_MAX_TEXELS) {
        return;
    }
    const TexLayout *L = &t->L;
    int w = L->lvl_w[0], h = L->lvl_h[0];
    g_count++;
    fprintf(g_index, "reup tex=%llx fmt=0x%x size=%dx%d upload=%ld\n", (unsigned long long)t->addr, L->format, w, h, n);
    fflush(g_index);
    if ((long)w * h > REUP_MAX_TEXELS || L->lvl_offset[0] + L->lvl_size[0] > t->size) return;
    uint8_t *lin = malloc(L->lvl_linear_size[0]), *rgba = malloc((size_t)(w + 12) * (size_t)(h + 12) * 4);
    char path[700];
    snprintf(path, sizeof path, "%s/reup_%llx_%04ld_%dx%d_f%02x.png", g_dir, (unsigned long long)t->addr, n, w, h, L->format);
    if (lin && rgba) {
        tex_deswizzle_level(L, 0, (const uint8_t *)(uintptr_t)t->addr + L->lvl_offset[0], lin);
        if (to_rgba(L, lin, w, h, rgba)) tex_write_png(path, rgba, w, h);
    }
    free(lin);
    free(rgba);
}
