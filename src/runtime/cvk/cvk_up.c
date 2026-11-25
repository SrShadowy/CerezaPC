/*
 * CerezaPC cvk — guest texels -> Vulkan images.
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * cvk_tex_sync uploads a texture when its image does not hold the current texels: never filled, or a page written
 * since (cvk_watch.c). Each level of each layer is deswizzled (tex_deswizzle_level) straight into a staging ring;
 * ASTC is decoded on the CPU to RGBA8 (cvk_fmt.c makes ASTC textures RGBA8). The ring is reused once the submit that
 * read it has finished (the submits wait for the GPU: cvk_exec.c), so cvk_up_reset runs after each wait.
 * Not uploaded (counted per format): depth / stencil and multisample textures (only the GPU draws them), and
 * 3-component 8/16/32-bit formats (their Vulkan format has 4).
 */
#include <stdlib.h>
#include <string.h>

#include "cvk_internal.h"

#define CVK_RING_BYTES (64ull << 20)
#define CVK_SPILLS 1024             /* one-off buffers for what does not fit in the ring, per submit (loading bursts) */

typedef struct {
    VkBuffer buf;
    VkDeviceMemory mem;
    uint8_t *map;
    VkDeviceSize cap, used;
} Stage;

static Stage g_ring, g_spill[CVK_SPILLS];
static int g_nspill;
static uint8_t *g_tmp;              /* ASTC: the deswizzled blocks before decoding */
static size_t g_tmp_cap;
static long g_uploads, g_levels, g_bytes, g_out_of_bounds, g_no_stage, g_scaled_writes;
static long g_skipped[TEX_FMT_COUNT];

static int stage_make(Stage *s, VkDeviceSize cap) {
    memset(s, 0, sizeof *s);
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = cap,
                             .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    if (vkCreateBuffer(g_cvk.dev, &bi, NULL, &s->buf) != VK_SUCCESS) return 0;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(g_cvk.dev, s->buf, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size,
                               .memoryTypeIndex = cvk_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
    void *p = NULL;
    if (vkAllocateMemory(g_cvk.dev, &ai, NULL, &s->mem) != VK_SUCCESS) {
        vkDestroyBuffer(g_cvk.dev, s->buf, NULL);
        s->buf = VK_NULL_HANDLE;
        return 0;
    }
    vkBindBufferMemory(g_cvk.dev, s->buf, s->mem, 0);
    vkMapMemory(g_cvk.dev, s->mem, 0, VK_WHOLE_SIZE, 0, &p);
    s->map = p;
    s->cap = cap;
    return p != NULL;
}

static void stage_free(Stage *s) {
    if (s->mem) vkFreeMemory(g_cvk.dev, s->mem, NULL);
    if (s->buf) vkDestroyBuffer(g_cvk.dev, s->buf, NULL);
    memset(s, 0, sizeof *s);
}

static uint8_t *stage_alloc(VkDeviceSize n, VkBuffer *buf, VkDeviceSize *off) {
    VkDeviceSize need = (n + 15u) & ~(VkDeviceSize)15u;   /* offsets stay a multiple of every block size (8, 16) */
    if (!g_ring.buf && !stage_make(&g_ring, CVK_RING_BYTES)) return NULL;
    if (g_ring.used + need <= g_ring.cap) {
        *buf = g_ring.buf;
        *off = g_ring.used;
        g_ring.used += need;
        return g_ring.map + *off;
    }
    if (g_nspill == CVK_SPILLS || !stage_make(&g_spill[g_nspill], need)) return NULL;
    Stage *s = &g_spill[g_nspill++];
    *buf = s->buf;
    *off = 0;
    return s->map;
}

void cvk_up_reset(void) {
    g_ring.used = 0;
    for (int i = 0; i < g_nspill; i++) stage_free(&g_spill[i]);
    g_nspill = 0;
}

static uint8_t *scratch(size_t n) {
    if (n <= g_tmp_cap) return g_tmp;
    uint8_t *p = realloc(g_tmp, n);
    if (!p) return NULL;
    g_tmp = p;
    g_tmp_cap = n;
    return p;
}

/* 0 the guest bytes are the image's, 1 ASTC (decoded to RGBA8), -1 not uploaded */
int cvk_up_kind(const CvkTex *t) {
    const TexFormat *f = tex_format(t->format);
    if (!f || t->samples > 1 || cvk_aspect(cvk_vkformat(t->format)) != VK_IMAGE_ASPECT_COLOR_BIT) return -1;
    if (f->codec == TEX_CODEC_ASTC) return 1;
    if (!f->compressed && f->bpb % 3 == 0) return -1;       /* RGB8 / RGB16 / RGB32: 3 components, Vulkan has 4 */
    return 0;
}

static int upload_level(VkCommandBuffer cmd, CvkTex *t, int kind, int layer, int lvl) {
    const TexLayout *L = &t->L;
    size_t at = (size_t)layer * L->layer_stride + L->lvl_offset[lvl];
    if (at + L->lvl_size[lvl] > t->size) {
        g_out_of_bounds++;
        return 1;                                        /* never in bounds: skipped for good (counted), not retried */
    }
    const uint8_t *src = (const uint8_t *)(uintptr_t)t->addr + at;
    int w = L->lvl_w[lvl], h = L->lvl_h[lvl], d = L->lvl_d[lvl];
    size_t lin = L->lvl_linear_size[lvl];
    size_t out = kind == 1 ? (size_t)w * (size_t)h * (size_t)d * 4 : lin;
    VkBuffer buf;
    VkDeviceSize off;
    uint8_t *dst = stage_alloc(out, &buf, &off);
    if (!dst) {
        g_no_stage++;
        return 0;
    }
    if (kind == 0) {
        tex_deswizzle_level(L, lvl, src, dst);
    } else {
        uint8_t *blocks = scratch(lin);
        if (!blocks) return 0;
        tex_deswizzle_level(L, lvl, src, blocks);
        size_t in_slice = lin / (size_t)d, out_slice = (size_t)w * (size_t)h * 4;
        for (int z = 0; z < d; z++) tex_decode_rgba8(t->format, blocks + z * in_slice, w, h, dst + z * out_slice);
    }
    VkBufferImageCopy r = {
        .bufferOffset = off,
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)lvl, L->is3d ? 0u : (uint32_t)layer, 1},
        .imageExtent = {(uint32_t)w, (uint32_t)h, L->is3d ? (uint32_t)d : 1u},
    };
    vkCmdCopyBufferToImage(cmd, buf, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    g_levels++;
    g_bytes += (long)out;
    return 1;
}

int cvk_tex_sync(VkCommandBuffer cmd, CvkTex *t) {
    if (!t || !t->addr || !cvk_tex_image(t)) return 0;
    int written = cvk_watch_written(t->addr, t->size, t->seen);      /* always asked: it takes the pending writes */
    if (t->filled && !written) return 1;
    uint32_t epoch = cvk_watch_epoch();
    if (t->scale != 1.0f) {                              /* a scaled target: the game only draws into it (cvk_scale.c) */
        if (t->filled) g_scaled_writes++;
        t->filled = 1;
        t->seen = epoch;
        return 1;
    }
    int kind = cvk_up_kind(t);
    t->filled = 1;
    t->seen = epoch;
    if (kind < 0) {
        if (t->format >= 0 && t->format < TEX_FMT_COUNT) g_skipped[t->format]++;
        return 0;
    }
    cvk_tex_layout(cmd, t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    int layers = t->L.is3d ? 1 : t->L.layers, missed = 0;
    for (int layer = 0; layer < layers; layer++) {
        for (int lvl = 0; lvl < t->L.levels && lvl < t->levels; lvl++) missed |= !upload_level(cmd, t, kind, layer, lvl);
    }
    if (missed) t->filled = 0;                           /* a level got no staging space: the next use uploads again */
    g_uploads++;
    return !missed;
}

void cvk_tex_drawn(CvkTex *t) {
    if (!t) return;
    if (t->addr) cvk_watch_written(t->addr, t->size, t->seen);      /* writes before the draw are superseded */
    t->filled = 1;
    t->seen = cvk_watch_epoch();
}

void cvk_up_report(FILE *out) {
    fprintf(out, "cvk: uploads %ld (%ld levels, %ld MiB), %ld levels out of bounds, %ld without staging space, "
                 "%ld CPU writes to scaled targets not taken", g_uploads, g_levels, g_bytes >> 20, g_out_of_bounds, g_no_stage,
            g_scaled_writes);
    for (int i = 0; i < TEX_FMT_COUNT; i++) {
        if (g_skipped[i]) fprintf(out, ", not uploaded fmt 0x%x: %ld", i, g_skipped[i]);
    }
    fprintf(out, "\n");
}
