/*
 * CerezaPC cvk — copies, clears, downsamples, counters and events of NVN command buffers.
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * Recorded as CVK_OP_XFER (one CvkXfer each), run by cvk_exec.c outside any pass, in command order:
 *   - buffer -> buffer, buffer clear: on the GPU between ring spans; the destination counts as written (cvk_buf.c
 *     copies it back to guest memory after the submit), so later readers of the submit see it;
 *   - buffer -> texture: into the texture's guest storage on the CPU (cvk_texels_copy) and marked: the next use
 *     uploads it, in any format (ASTC and depth images do not hold the guest's bytes);
 *   - texture -> buffer: GPU copy when the image holds the guest's bytes, else from guest storage;
 *   - texture -> texture, downsample, DrawTexture: GPU copy or blit; the destination counts as drawn;
 *   - counters, values, events: written to guest memory when the commands run (the submit waits for the GPU, so the
 *     game reads them after the GPU work before them).
 */
#include <string.h>
#include <time.h>

#include "cvk_draw.h"

enum { X_BUF_BUF = 1, X_BUF_FILL, X_BUF_TEX, X_TEX_BUF, X_TEX_TEX, X_CLEAR_TEX, X_DOWNSAMPLE, X_COUNTER, X_VALUE, X_EVENT,
       X_DRAW_TEX };

typedef struct {
    uint32_t kind, flags;
    CvkTex *src, *dst;
    NvnVkTexView sv, dv;
    uint8_t has_sv, has_dv;
    int32_t sr[6], dr[6];           /* NVNcopyRegion x, y, z, w, h, d */
    float sf[4], df[4];             /* DrawTexture regions x0, y0, x1, y1 */
    uint64_t saddr, daddr, size, handle;
    int64_t row, img;               /* copy row / image strides */
    uint32_t value[4];
} CvkXfer;

static long g_count[X_DRAW_TEX + 1], g_cpu_path, g_skipped;

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* ---- recording */
static void rec(Ctx *c, CvkXfer *x) {
    CvkCmdBuf *cb = cvk_cmd_of(A0);
    if (cb) {
        x->row = cb->copy_row_stride;
        x->img = cb->copy_image_stride;
    }
    cvk_rec_op(A0, CVK_OP_XFER, NULL, 0, x, sizeof *x);
}

static void tex_arg(uint64_t tex, uint64_t view, CvkTex **t, NvnVkTexView *v, uint8_t *has) {
    *t = tex >= 0x1000 ? cvk_tex_of(tex) : NULL;
    *has = view >= 0x1000;
    if (*has) *v = *(const NvnVkTexView *)(uintptr_t)view;
}

static void region(uint64_t addr, int32_t *r) {
    if (addr >= 0x1000) memcpy(r, (const void *)(uintptr_t)addr, 24);
    else memset(r, 0, 24);
}

static void copy_buf_buf(Ctx *c) { CvkXfer x = {.kind = X_BUF_BUF, .saddr = A1, .daddr = A2, .size = A3}; rec(c, &x); }
static void clear_buf(Ctx *c) { CvkXfer x = {.kind = X_BUF_FILL, .daddr = A1, .size = A2, .value = {(uint32_t)A3}}; rec(c, &x); }

static void copy_buf_tex(Ctx *c) {                       /* (cmd, src address, texture, view, region, flags) */
    CvkXfer x = {.kind = X_BUF_TEX, .saddr = A1, .flags = (uint32_t)c->x[5]};
    tex_arg(A2, A3, &x.dst, &x.dv, &x.has_dv);
    region(c->x[4], x.dr);
    rec(c, &x);
}
static void copy_tex_buf(Ctx *c) {                       /* (cmd, texture, view, region, dst address, flags) */
    CvkXfer x = {.kind = X_TEX_BUF, .daddr = c->x[4], .flags = (uint32_t)c->x[5]};
    tex_arg(A1, A2, &x.src, &x.sv, &x.has_sv);
    region(A3, x.sr);
    rec(c, &x);
}
static void copy_tex_tex(Ctx *c) {                       /* (cmd, src, view, region, dst, view, region, flags) */
    CvkXfer x = {.kind = X_TEX_TEX, .flags = (uint32_t)c->x[7]};
    tex_arg(A1, A2, &x.src, &x.sv, &x.has_sv);
    region(A3, x.sr);
    tex_arg(c->x[4], c->x[5], &x.dst, &x.dv, &x.has_dv);
    region(c->x[6], x.dr);
    rec(c, &x);
}
static void clear_tex(Ctx *c) {                          /* (cmd, texture, view, region, color[4], channel mask) */
    CvkXfer x = {.kind = X_CLEAR_TEX, .flags = (uint32_t)c->x[5]};
    tex_arg(A1, A2, &x.dst, &x.dv, &x.has_dv);
    region(A3, x.dr);
    if (c->x[4] >= 0x1000) memcpy(x.value, (const void *)(uintptr_t)c->x[4], 16);
    rec(c, &x);
}
static void downsample(Ctx *c) {                         /* (cmd, src, dst) */
    CvkXfer x = {.kind = X_DOWNSAMPLE};
    tex_arg(A1, 0, &x.src, &x.sv, &x.has_sv);
    tex_arg(A2, 0, &x.dst, &x.dv, &x.has_dv);
    rec(c, &x);
}
static void downsample_view(Ctx *c) {                    /* (cmd, src, src view, dst, dst view) */
    CvkXfer x = {.kind = X_DOWNSAMPLE};
    tex_arg(A1, A2, &x.src, &x.sv, &x.has_sv);
    tex_arg(A3, c->x[4], &x.dst, &x.dv, &x.has_dv);
    rec(c, &x);
}
static void report_counter(Ctx *c) { CvkXfer x = {.kind = X_COUNTER, .value = {(uint32_t)A1}, .daddr = A2}; rec(c, &x); }
static void report_value(Ctx *c) { CvkXfer x = {.kind = X_VALUE, .value = {(uint32_t)A1}, .daddr = A2}; rec(c, &x); }
static void draw_texture(Ctx *c) {                       /* (cmd, texture handle, dst region, src region): float x0 y0 x1 y1 */
    CvkXfer x = {.kind = X_DRAW_TEX, .handle = A1};
    if (A2 >= 0x1000) memcpy(x.df, (const void *)(uintptr_t)A2, 16);
    if (A3 >= 0x1000) memcpy(x.sf, (const void *)(uintptr_t)A3, 16);
    rec(c, &x);
}

/* (cmd, event, signal mode 0 write / 1 add, location, flags, value): the event's storage word, cvk_get.c */
uint64_t cvk_event_storage(uint64_t event);
static void signal_event(Ctx *c) {
    CvkXfer x = {.kind = X_EVENT, .daddr = cvk_event_storage(A1), .value = {(uint32_t)A2, (uint32_t)c->x[5]}};
    if (x.daddr) rec(c, &x);
}
static void set_row_stride(Ctx *c) { CvkCmdBuf *cb = cvk_cmd_of(A0); if (cb) cb->copy_row_stride = (int64_t)A1; }
static void set_image_stride(Ctx *c) { CvkCmdBuf *cb = cvk_cmd_of(A0); if (cb) cb->copy_image_stride = (int64_t)A1; }
static void get_row_stride(Ctx *c) { CvkCmdBuf *cb = cvk_cmd_of(A0); RET(cb ? cb->copy_row_stride : 0); }
static void get_image_stride(Ctx *c) { CvkCmdBuf *cb = cvk_cmd_of(A0); RET(cb ? cb->copy_image_stride : 0); }

ImportFn cvk_pick_xfer(const char *name) {
    static const struct { const char *n; ImportFn fn; } tab[] = {
        {"nvnCommandBufferCopyBufferToBuffer", copy_buf_buf}, {"nvnCommandBufferClearBuffer", clear_buf},
        {"nvnCommandBufferCopyBufferToTexture", copy_buf_tex}, {"nvnCommandBufferCopyTextureToBuffer", copy_tex_buf},
        {"nvnCommandBufferCopyTextureToTexture", copy_tex_tex}, {"nvnCommandBufferClearTexture", clear_tex},
        {"nvnCommandBufferClearTexturei", clear_tex}, {"nvnCommandBufferClearTextureui", clear_tex},
        {"nvnCommandBufferDownsample", downsample}, {"nvnCommandBufferDownsampleTextureView", downsample_view},
        {"nvnCommandBufferTiledDownsample", downsample}, {"nvnCommandBufferTiledDownsampleTextureView", downsample_view},
        {"nvnCommandBufferReportCounter", report_counter}, {"nvnCommandBufferReportValue", report_value},
        {"nvnCommandBufferDrawTexture", draw_texture}, {"nvnCommandBufferSignalEvent", signal_event},
        {"nvnCommandBufferSetCopyRowStride", set_row_stride}, {"nvnCommandBufferSetCopyImageStride", set_image_stride},
        {"nvnCommandBufferGetCopyRowStride", get_row_stride}, {"nvnCommandBufferGetCopyImageStride", get_image_stride},
    };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++) {
        if (strcmp(name, tab[i].n) == 0) return tab[i].fn;
    }
    return NULL;
}

/* ---- execution */
static void full_barrier(VkCommandBuffer cmd) {
    VkMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                         .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, NULL, 0, NULL);
}

/* the image level / layer / offset / extent a region names (in texels; z: a 3D slice or a layer) */
static VkImageSubresourceLayers subres(const CvkTex *t, const NvnVkTexView *v, int has, const int32_t *r, VkOffset3D *o,
                                       VkExtent3D *e) {
    int lvl = has && (v->set & 1) ? v->lvl0 : 0, lay = has && (v->set & 2) ? v->lay0 : 0;
    if (lvl < 0 || lvl >= t->levels) lvl = 0;
    int is3d = t->target == 2;
    float sc = t->scale > 0 ? t->scale : 1.0f;            /* a scaled target: the region in image pixels (cvk_scale.c) */
    int iw = t->iw >> lvl ? t->iw >> lvl : 1, ih = t->ih >> lvl ? t->ih >> lvl : 1;
    *o = (VkOffset3D){(int32_t)((float)r[0] * sc + 0.5f), (int32_t)((float)r[1] * sc + 0.5f), is3d ? r[2] : 0};
    *e = (VkExtent3D){r[3] > 0 ? (uint32_t)((float)r[3] * sc + 0.5f) : (uint32_t)iw,
                      r[4] > 0 ? (uint32_t)((float)r[4] * sc + 0.5f) : (uint32_t)ih, is3d ? (uint32_t)(r[5] > 0 ? r[5] : 1) : 1u};
    uint32_t layers = is3d ? 1u : (uint32_t)(r[5] > 0 ? r[5] : 1);
    return (VkImageSubresourceLayers){t->aspect, (uint32_t)lvl, (uint32_t)(lay + (is3d ? 0 : r[2])), layers};
}

/* the image holds the guest's bytes for this format (no ASTC decode, no depth widening) */
static int same_bytes(const CvkTex *t) { return cvk_up_kind(t) == 0 && t->aspect == VK_IMAGE_ASPECT_COLOR_BIT; }

static void tex_ready(VkCommandBuffer cmd, CvkTex *t, VkImageLayout layout) {
    cvk_tex_sync(cmd, t);
    cvk_tex_layout(cmd, t, layout);
}

static void run_tex_buf(VkCommandBuffer cmd, const CvkXfer *x) {
    const TexFormat *f = tex_format(x->src->format);
    if (!f || !cvk_tex_image(x->src)) return;
    if (!same_bytes(x->src) || x->src->scale != 1.0f) {  /* from guest storage (shortcut: what only the GPU drew is not there) */
        cvk_texels_copy(x->src, x->has_sv ? &x->sv : NULL, x->sr, (uint8_t *)(uintptr_t)x->daddr, x->row, x->img, 0);
        g_cpu_path++;
        return;
    }
    VkOffset3D o;
    VkExtent3D e;
    VkImageSubresourceLayers sl = subres(x->src, &x->sv, x->has_sv, x->sr, &o, &e);
    uint64_t row = x->row > 0 ? (uint64_t)x->row : (uint64_t)((e.width + f->bw - 1) / f->bw) * f->bpb;
    uint64_t img = x->img > 0 ? (uint64_t)x->img : row * ((e.height + f->bh - 1) / f->bh);
    CvkSpan sp;
    if (row % f->bpb || !cvk_buf_copy_w(x->daddr, img * (e.depth > sl.layerCount ? e.depth : sl.layerCount), &sp)) {
        g_skipped++;
        return;
    }
    tex_ready(cmd, x->src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy r = {.bufferOffset = sp.off, .bufferRowLength = (uint32_t)(row / f->bpb * f->bw),
                           .bufferImageHeight = (uint32_t)(img / row * f->bh), .imageSubresource = sl, .imageOffset = o,
                           .imageExtent = e};
    vkCmdCopyImageToBuffer(cmd, x->src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, sp.buf, 1, &r);
}

static void run_tex_tex(VkCommandBuffer cmd, const CvkXfer *x, int blit_whole) {
    if (!cvk_tex_image(x->src) || !cvk_tex_image(x->dst) || x->src == x->dst) {
        g_skipped++;
        return;
    }
    VkOffset3D so, dof;
    VkExtent3D se, de;
    int32_t zero[6] = {0};
    VkImageSubresourceLayers ss = subres(x->src, &x->sv, x->has_sv, blit_whole ? zero : x->sr, &so, &se);
    VkImageSubresourceLayers ds = subres(x->dst, &x->dv, x->has_dv, blit_whole ? zero : x->dr, &dof, &de);
    tex_ready(cmd, x->src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    if (!blit_whole && (se.width != de.width || se.height != de.height)) cvk_tex_sync(cmd, x->dst);
    cvk_tex_drawn(x->dst);
    cvk_tex_layout(cmd, x->dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (!blit_whole && se.width == de.width && se.height == de.height && x->src->vkformat == x->dst->vkformat) {
        VkImageCopy r = {ss, so, ds, dof, se};
        vkCmdCopyImage(cmd, x->src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, x->dst->image,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        return;
    }
    VkImageBlit b = {.srcSubresource = ss, .dstSubresource = ds};
    b.srcOffsets[0] = so;
    b.srcOffsets[1] = (VkOffset3D){so.x + (int32_t)se.width, so.y + (int32_t)se.height, so.z + (int32_t)se.depth};
    b.dstOffsets[0] = dof;
    b.dstOffsets[1] = (VkOffset3D){dof.x + (int32_t)de.width, dof.y + (int32_t)de.height, dof.z + (int32_t)de.depth};
    int linear = (blit_whole || (x->flags & 1)) && x->src->aspect == VK_IMAGE_ASPECT_COLOR_BIT;   /* LINEAR_FILTER bit */
    vkCmdBlitImage(cmd, x->src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, x->dst->image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
}

static void run_clear_tex(VkCommandBuffer cmd, const CvkXfer *x) {
    CvkTex *t = x->dst;
    if (!cvk_tex_image(t) || t->aspect != VK_IMAGE_ASPECT_COLOR_BIT) {
        g_skipped++;
        return;
    }
    VkOffset3D o;
    VkExtent3D e;
    VkImageSubresourceLayers sl = subres(t, &x->dv, x->has_dv, x->dr, &o, &e);
    int lvl_w = t->iw >> sl.mipLevel ? t->iw >> sl.mipLevel : 1, lvl_h = t->ih >> sl.mipLevel ? t->ih >> sl.mipLevel : 1;
    if (o.x || o.y || (int)e.width != lvl_w || (int)e.height != lvl_h || (x->flags & 15) != 15) {
        g_skipped++;                                     /* shortcut: part of a level / some channels: none seen yet */
        return;
    }
    cvk_tex_drawn(t);
    cvk_tex_layout(cmd, t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearColorValue v;
    memcpy(&v, x->value, 16);
    VkImageSubresourceRange r = {VK_IMAGE_ASPECT_COLOR_BIT, sl.mipLevel, 1, sl.baseArrayLayer, sl.layerCount};
    vkCmdClearColorImage(cmd, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &v, 1, &r);
}

/* DrawTexture: the texture's region scaled into the first bound target (shortcut: a blit, without the sampler) */
static void run_draw_tex(VkCommandBuffer cmd, const CvkDrawState *s, const CvkPass *pass, const CvkXfer *x) {
    uint32_t id = (uint32_t)x->handle & 0xfffffu;
    CvkTex *src = s->tpool && id < s->tpool->count ? s->tpool->tex[id] : NULL, *dst = cvk_pass_target(pass);
    if (!src || !dst || !cvk_tex_image(src) || !cvk_tex_image(dst) || src == dst) {
        g_skipped++;
        return;
    }
    tex_ready(cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    cvk_tex_drawn(dst);
    cvk_tex_layout(cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageBlit b = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}};
    float ds = dst->scale > 0 ? dst->scale : 1.0f, ss = src->scale > 0 ? src->scale : 1.0f;
    for (int k = 0; k < 2; k++) {
        b.srcOffsets[k] = (VkOffset3D){(int32_t)(x->sf[2 * k] * ss), (int32_t)(x->sf[2 * k + 1] * ss), k};
        b.dstOffsets[k] = (VkOffset3D){(int32_t)(x->df[2 * k] * ds), (int32_t)(x->df[2 * k + 1] * ds), k};
    }
    vkCmdBlitImage(cmd, src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   1, &b, VK_FILTER_LINEAR);
}

void cvk_xfer_run(VkCommandBuffer cmd, CvkPass *pass, const CvkDrawState *s, const void *blob) {
    const CvkXfer *x = blob;
    CvkSpan a, b;
    if (x->kind <= X_DRAW_TEX) g_count[x->kind]++;
    if (x->kind == X_COUNTER || x->kind == X_VALUE || x->kind == X_EVENT) {
        if (x->daddr < 0x1000) return;
        uint64_t rep[2] = {x->value[0] == 1 ? 1u : 0u, now_ns()};    /* SAMPLES_PASSED: "visible"; the rest: 0 */
        if (x->kind == X_COUNTER) memcpy((void *)(uintptr_t)x->daddr, rep, 16);
        if (x->kind == X_VALUE) memcpy((void *)(uintptr_t)x->daddr, &x->value[0], 4);
        if (x->kind == X_EVENT) {                        /* signal mode 0 writes the value, 1 adds it */
            volatile uint32_t *ev = (volatile uint32_t *)(uintptr_t)x->daddr;
            *ev = x->value[0] ? *ev + x->value[1] : x->value[1];
        }
        cvk_buf_invalidate();
        return;
    }
    if (x->kind == X_BUF_TEX) {                          /* on the CPU: no GPU command, no pass to end */
        if (x->dst && x->dst->addr && x->saddr >= 0x1000)
            cvk_texels_copy(x->dst, x->has_dv ? &x->dv : NULL, x->dr, (uint8_t *)(uintptr_t)x->saddr, x->row, x->img, 1);
        return;
    }
    cvk_pass_end(cmd, pass);
    switch (x->kind) {
    case X_BUF_BUF:
        if (x->size && cvk_buf_copy(x->saddr, x->size, &a) && cvk_buf_copy_w(x->daddr, x->size, &b)) {
            VkBufferCopy r = {a.off, b.off, x->size};
            vkCmdCopyBuffer(cmd, a.buf, b.buf, 1, &r);
        }
        break;
    case X_BUF_FILL:
        if (x->size >= 4 && cvk_buf_copy_w(x->daddr, x->size, &b)) vkCmdFillBuffer(cmd, b.buf, b.off, x->size & ~3ull, x->value[0]);
        break;
    case X_TEX_BUF:
        if (x->src) run_tex_buf(cmd, x);
        break;
    case X_TEX_TEX:
    case X_DOWNSAMPLE:
        if (x->src && x->dst) run_tex_tex(cmd, x, x->kind == X_DOWNSAMPLE);
        break;
    case X_CLEAR_TEX:
        if (x->dst) run_clear_tex(cmd, x);
        break;
    case X_DRAW_TEX:
        run_draw_tex(cmd, s, pass, x);
        break;
    default:
        break;
    }
    full_barrier(cmd);
}

void cvk_xfer_report(FILE *out) {
    fprintf(out, "cvk: transfers: buffer copy %ld, fill %ld, buffer->texture %ld, texture->buffer %ld (%ld from guest storage), "
                 "texture copy %ld, clear %ld, downsample %ld, counters %ld, values %ld, events %ld, draw texture %ld; skipped %ld\n",
            g_count[X_BUF_BUF], g_count[X_BUF_FILL], g_count[X_BUF_TEX], g_count[X_TEX_BUF], g_cpu_path, g_count[X_TEX_TEX],
            g_count[X_CLEAR_TEX], g_count[X_DOWNSAMPLE], g_count[X_COUNTER], g_count[X_VALUE], g_count[X_EVENT],
            g_count[X_DRAW_TEX], g_skipped);
}
