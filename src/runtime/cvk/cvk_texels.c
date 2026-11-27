/*
 * CerezaPC cvk — CPU access to texels: nvnTextureWrite/ReadTexels(Strided), FlushTexels, InvalidateTexels.
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * WriteTexels swizzles the caller's rows into the texture's guest storage (as the real driver does); the image takes
 * them at its next use (cvk_tex_sync), through the write watch. Storage is coherent here, so Flush / Invalidate only
 * mark the range.
 */
#include <string.h>

#include "cvk_internal.h"

static long g_writes, g_clipped;

/* the byte offset of block (x, y) of slice z inside one level */
static size_t block_offset(const TexLayout *L, int lvl, int x, int y, int z) {
    if (L->linear) return (size_t)y * L->stride + (size_t)x * (size_t)L->bpb;
    int wbytes = L->lvl_wb[lvl] * L->bpb;
    return tex_bl_offset_ext(x * L->bpb, y, z, wbytes, L->lvl_gobs_x[lvl], L->lvl_hb[lvl], L->lvl_bw_log2[lvl],
                             L->lvl_bh_log2[lvl], L->lvl_bd_log2[lvl]);
}

/* Rows of blocks <-> the texture's guest storage (to_texture: into it, marked for the write watch). region:
 * NVNcopyRegion {xoffset, yoffset, zoffset, width, height, depth} in texels; z is a slice of a 3D level or a layer of the
 * others. Used by WriteTexels / ReadTexels and the buffer <-> texture copies (cvk_xfer.c).
 * shortcut: one block at a time (fonts and small tables); a whole-level path if it is measured */
int cvk_texels_copy(CvkTex *t, const NvnVkTexView *v, const int32_t *rg, uint8_t *data, int64_t row_stride,
                    int64_t img_stride, int to_texture) {
    const TexLayout *L = &t->L;
    int lvl = v && (v->set & 1) ? v->lvl0 : 0;
    int lay0 = v && (v->set & 2) ? v->lay0 : 0;
    if (lvl < 0 || lvl >= L->levels || lay0 < 0) return 0;
    int ox = (rg[0] > 0 ? rg[0] : 0) / L->bw, oy = (rg[1] > 0 ? rg[1] : 0) / L->bh, oz = rg[2] > 0 ? rg[2] : 0;
    int wb = L->lvl_wb[lvl], hb = L->lvl_hb[lvl];
    int ex = rg[3] > 0 ? (rg[3] + L->bw - 1) / L->bw : wb;
    int ey = rg[4] > 0 ? (rg[4] + L->bh - 1) / L->bh : hb;
    int slices = rg[5] > 0 ? rg[5] : 1;
    if (ox >= wb || oy >= hb) return 0;
    if (ex > wb - ox) ex = wb - ox;
    if (ey > hb - oy) ey = hb - oy;
    size_t in_row = row_stride > 0 ? (size_t)row_stride : (size_t)ex * (size_t)L->bpb;
    size_t in_img = img_stride > 0 ? (size_t)img_stride : in_row * (size_t)ey;
    uint8_t *tex = (uint8_t *)(uintptr_t)t->addr;
    size_t packed_row = (size_t)wb * (size_t)L->bpb;
    int whole_level = (ox == 0 && oy == 0 && ex == wb && ey == hb && in_row == packed_row &&
                       (!L->linear || L->stride == packed_row));
    if (whole_level && (!L->is3d || (oz == 0 && slices == L->lvl_d[lvl]))) {
        int layer_loop = L->is3d ? 1 : slices;
        int ok_layers = 0;
        for (int s = 0; s < layer_loop; s++) {
            int layer = L->is3d ? 0 : lay0 + oz + s;
            if (layer >= L->layers) break;
            size_t base = (size_t)layer * L->layer_stride + L->lvl_offset[lvl];
            if (base + L->lvl_size[lvl] > t->size) break;
            uint8_t *lin = data + (size_t)s * in_img;
            if (to_texture) {
                tex_swizzle_level(L, lvl, lin, tex + base);
            } else {
                tex_deswizzle_level(L, lvl, tex + base, lin);
            }
            ok_layers++;
        }
        if (ok_layers == layer_loop || lay0 + oz + ok_layers >= L->layers) {
            if (to_texture) {
        cvk_watch_mark(t->addr, t->size);
        t->watch_gen = 0;
    }
            g_writes++;
            return 1;
        }
    }
    for (int s = 0; s < slices; s++) {
        int z = L->is3d ? oz + s : 0;
        int layer = L->is3d ? 0 : lay0 + oz + s;
        if (z >= L->lvl_d[lvl] || layer >= L->layers) break;
        size_t base = (size_t)layer * L->layer_stride + L->lvl_offset[lvl];
        uint8_t *lin = data + (size_t)s * in_img;
        for (int y = 0; y < ey; y++) {
            for (int x = 0; x < ex; x++) {
                size_t o = base + block_offset(L, lvl, ox + x, oy + y, z);
                if (o + (size_t)L->bpb > t->size) {
                    g_clipped++;
                    continue;
                }
                uint8_t *l = lin + (size_t)y * in_row + (size_t)x * (size_t)L->bpb;
                if (to_texture) {
                    memcpy(tex + o, l, (size_t)L->bpb);
                } else {
                    memcpy(l, tex + o, (size_t)L->bpb);
                }
            }
        }
    }
    if (to_texture) {
        cvk_watch_mark(t->addr, t->size);
        t->watch_gen = 0;
    }
    g_writes++;
    return 1;
}

static void write_call(Ctx *c, int64_t row_stride, int64_t img_stride) {   /* (texture, view, region, data[, strides]) */
    CvkTex *t = cvk_tex_of(A0);
    if (!t || !t->addr || A2 < 0x1000 || A3 < 0x1000) return;
    const NvnVkTexView *v = A1 >= 0x1000 ? (const NvnVkTexView *)(uintptr_t)A1 : NULL;
    cvk_texdiag_write(t, (const int32_t *)(uintptr_t)A2, (const uint8_t *)(uintptr_t)A3, row_stride);   /* CVK_DUMP_TEXELS */
    cvk_texels_copy(t, v, (const int32_t *)(uintptr_t)A2, (uint8_t *)(uintptr_t)A3, row_stride, img_stride, 1);
}

static void tex_write(Ctx *c) { write_call(c, 0, 0); }

/* ReadTexels(Strided): from guest storage. shortcut: what the GPU drew into the texture and never reached guest memory is
 * not seen (the game reads texels it wrote itself; a GPU readback comes if a caller needs one) */
static void read_call(Ctx *c, int64_t row_stride, int64_t img_stride) {
    CvkTex *t = cvk_tex_of(A0);
    if (!t || !t->addr || A2 < 0x1000 || A3 < 0x1000) return;
    const NvnVkTexView *v = A1 >= 0x1000 ? (const NvnVkTexView *)(uintptr_t)A1 : NULL;
    cvk_texels_copy(t, v, (const int32_t *)(uintptr_t)A2, (uint8_t *)(uintptr_t)A3, row_stride, img_stride, 0);
}
static void tex_read(Ctx *c) { read_call(c, 0, 0); }
static void tex_read_strided(Ctx *c) { read_call(c, (int64_t)c->x[4], (int64_t)c->x[5]); }
static void tex_write_strided(Ctx *c) { write_call(c, (int64_t)c->x[4], (int64_t)c->x[5]); }

static void tex_flush(Ctx *c) {
    CvkTex *t = cvk_tex_of(A0);
    if (t && t->addr) {
        cvk_watch_mark(t->addr, t->size);
        t->watch_gen = 0;
    }
}

ImportFn cvk_pick_texels(const char *name) {
    static const struct { const char *n; ImportFn fn; } tab[] = {
        {"nvnTextureWriteTexels", tex_write}, {"nvnTextureWriteTexelsStrided", tex_write_strided},
        {"nvnTextureFlushTexels", tex_flush}, {"nvnTextureInvalidateTexels", tex_flush},
        {"nvnTextureReadTexels", tex_read}, {"nvnTextureReadTexelsStrided", tex_read_strided},
    };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++) {
        if (strcmp(name, tab[i].n) == 0) return tab[i].fn;
    }
    return NULL;
}

void cvk_texels_report(FILE *out) {
    fprintf(out, "cvk: WriteTexels %ld (%ld blocks outside the storage)\n", g_writes, g_clipped);
}
