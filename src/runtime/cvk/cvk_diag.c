/*
 * CerezaPC cvk — test tools:
 *   CEREZA_SHOT_FRAME=N        one capture of presented frame N to CEREZA_SHOT_PATH (default /tmp/cereza_shot.ppm)
 *   CEREZA_SHOT_EVERY=N        one capture every N frames, to <CEREZA_SHOT_PATH>.<frame>.ppm
 *   CEREZA_EXIT_FRAME=N        the run ends after frame N (cvk_report is printed first)
 *   CEREZA_SHOT_WINDOW=1       the captures take the picture as shown in the window (after the scaling filter and
 *                              anti-aliasing, cvk_post.c) instead of the game's window texture; a picture made by frame
 *                              generation (cvk_fg.c) is written beside it as <name>.mid.ppm
 *   CVK_DUMP_TEX=<dir>         each texture registered in a pool is uploaded, level 0 / layer 0 is read back from the GPU
 *                              and compared with a CPU decode of the guest texels; the GPU's is written as PNG
 *                              (CVK_DUMP_MAX, default 300 textures)
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cvk_internal.h"

static int g_shot_frame = -1, g_shot_every, g_shot_from, g_exit_frame, g_dump_max, g_shot_window;
static char g_shot_path[512], g_dump_dir[512];
static long g_frame, g_dumped, g_dump_same, g_dump_differ;

static void diag_options(void) {
    if (g_shot_frame != -1) return;
    const char *e = getenv("CEREZA_SHOT_FRAME");
    g_shot_frame = e && *e ? atoi(e) : 0;
    e = getenv("CEREZA_SHOT_EVERY");
    g_shot_every = e && *e ? atoi(e) : 0;
    e = getenv("CEREZA_SHOT_FROM");             /* CEREZA_SHOT_EVERY starts at this frame (consecutive captures of one moment) */
    g_shot_from = e && *e ? atoi(e) : 0;
    e = getenv("CEREZA_EXIT_FRAME");
    g_exit_frame = e && *e ? atoi(e) : 0;
    e = getenv("CEREZA_SHOT_PATH");
    snprintf(g_shot_path, sizeof g_shot_path, "%s", e && *e ? e : "/tmp/cereza_shot.ppm");
    e = getenv("CVK_DUMP_TEX");
    snprintf(g_dump_dir, sizeof g_dump_dir, "%s", e && *e ? e : "");
    e = getenv("CEREZA_SHOT_WINDOW");
    g_shot_window = e && *e == '1';
    e = getenv("CVK_DUMP_MAX");
    g_dump_max = e && *e ? atoi(e) : 300;
}

static void write_ppm(const char *path, const uint8_t *px, int w, int h, int bgra) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        const uint8_t *p = px + (size_t)i * 4;
        uint8_t rgb[3] = {bgra ? p[2] : p[0], p[1], bgra ? p[0] : p[2]};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

typedef struct { VkBuffer buf; VkDeviceMemory mem; VkCommandBuffer cmd; void *map; } Readback;

static int rb_begin(Readback *r, VkDeviceSize size) {
    memset(r, 0, sizeof *r);
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
                             .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    if (vkCreateBuffer(g_cvk.dev, &bi, NULL, &r->buf) != VK_SUCCESS) return 0;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(g_cvk.dev, r->buf, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size,
                               .memoryTypeIndex = cvk_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
    if (vkAllocateMemory(g_cvk.dev, &ai, NULL, &r->mem) != VK_SUCCESS) {
        vkDestroyBuffer(g_cvk.dev, r->buf, NULL);
        return 0;
    }
    vkBindBufferMemory(g_cvk.dev, r->buf, r->mem, 0);
    VkCommandBufferAllocateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_cvk.pool,
                                      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    vkAllocateCommandBuffers(g_cvk.dev, &ci, &r->cmd);
    VkCommandBufferBeginInfo b = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                  .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(r->cmd, &b);
    return 1;
}

/* submits, waits, maps: r->map holds the copied bytes until rb_end */
static int rb_wait(Readback *r) {
    vkEndCommandBuffer(r->cmd);
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &r->cmd};
    vkQueueSubmit(g_cvk.queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(g_cvk.queue);
    return vkMapMemory(g_cvk.dev, r->mem, 0, VK_WHOLE_SIZE, 0, &r->map) == VK_SUCCESS;
}

static void rb_end(Readback *r) {
    if (r->map) vkUnmapMemory(g_cvk.dev, r->mem);
    vkFreeCommandBuffers(g_cvk.dev, g_cvk.pool, 1, &r->cmd);
    vkFreeMemory(g_cvk.dev, r->mem, NULL);
    vkDestroyBuffer(g_cvk.dev, r->buf, NULL);
}

static void copy_level0(VkCommandBuffer cmd, CvkTex *t, VkBuffer buf) {
    cvk_tex_layout(cmd, t, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy r = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                           .imageExtent = {(uint32_t)t->iw, (uint32_t)t->ih, 1}};
    vkCmdCopyImageToBuffer(cmd, t->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &r);
}

/* Copies level 0 of the window texture to the host and writes it. */
static void capture(CvkTex *t, const char *path) {
    int bgra = t->vkformat == VK_FORMAT_B8G8R8A8_UNORM || t->vkformat == VK_FORMAT_B8G8R8A8_SRGB;
    int rgba = t->vkformat == VK_FORMAT_R8G8B8A8_UNORM || t->vkformat == VK_FORMAT_R8G8B8A8_SRGB;
    if (!t->image || (!bgra && !rgba)) return;
    Readback r;
    if (!rb_begin(&r, (VkDeviceSize)t->iw * (VkDeviceSize)t->ih * 4)) return;
    copy_level0(r.cmd, t, r.buf);
    if (rb_wait(&r)) write_ppm(path, r.map, t->iw, t->ih, bgra);
    rb_end(&r);
}

/* The window texture's level 0 as BGRA, malloc'd, for the PC menu's backdrop (called with g_cvk.lock held, a rare one-off). */
int cvk_diag_read_window(CvkTex *t, uint8_t **bgra, int *w, int *h) {
    int is_bgra = t->vkformat == VK_FORMAT_B8G8R8A8_UNORM || t->vkformat == VK_FORMAT_B8G8R8A8_SRGB;
    int is_rgba = t->vkformat == VK_FORMAT_R8G8B8A8_UNORM || t->vkformat == VK_FORMAT_R8G8B8A8_SRGB;
    if (!t->image || t->iw <= 0 || t->ih <= 0 || (!is_bgra && !is_rgba)) return 0;
    Readback r;
    if (!rb_begin(&r, (VkDeviceSize)t->iw * (VkDeviceSize)t->ih * 4)) return 0;
    copy_level0(r.cmd, t, r.buf);
    int ok = rb_wait(&r);
    size_t n = (size_t)t->iw * t->ih;
    uint8_t *out = ok ? malloc(n * 4) : NULL;
    if (out) {
        const uint8_t *src = r.map;
        for (size_t i = 0; i < n; i++) {
            out[i * 4 + 0] = src[i * 4 + (is_bgra ? 0 : 2)];
            out[i * 4 + 1] = src[i * 4 + 1];
            out[i * 4 + 2] = src[i * 4 + (is_bgra ? 2 : 0)];
            out[i * 4 + 3] = 255;
        }
        *bgra = out; *w = t->iw; *h = t->ih;
    }
    rb_end(&r);
    return out != NULL;
}

static int every_due(long frame) {
    return g_shot_every > 0 && frame >= g_shot_from && frame % g_shot_every == 0;
}

static int shot_due(long frame) {
    return (g_shot_frame > 0 && frame == g_shot_frame) || every_due(frame);
}

static int g_generated;                     /* the swapchain image being captured is a generated picture (cvk_swap.c) */
void cvk_diag_generated(int on) { g_generated = on; }

static void shot_path(char *out, size_t n, long frame) {
    const char *mid = g_generated ? ".mid" : "";
    size_t len = strlen(g_shot_path);
    int ext = len > 4 && !strcmp(g_shot_path + len - 4, ".ppm");
    if (every_due(frame)) snprintf(out, n, "%s.%ld%s.ppm", g_shot_path, frame, mid);
    else if (ext) snprintf(out, n, "%.*s%s.ppm", (int)(len - 4), g_shot_path, mid);
    else snprintf(out, n, "%s%s", g_shot_path, mid);
}

/* The swapchain image just submitted (its own frame is g_frame + 1): read back before it is presented. */
void cvk_diag_window(VkImage img, VkExtent2D ext, VkFormat fmt) {
    diag_options();
    if (!g_shot_window || !shot_due(g_frame + 1)) return;
    vkWaitForFences(g_cvk.dev, 1, &g_cvk.present_fence, VK_TRUE, UINT64_MAX);
    Readback r;
    if (!rb_begin(&r, (VkDeviceSize)ext.width * ext.height * 4)) return;
    VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                              .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT, .oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                              .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = img,
                              .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(r.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    VkBufferImageCopy c = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {ext.width, ext.height, 1}};
    vkCmdCopyImageToBuffer(r.cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, r.buf, 1, &c);
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    vkCmdPipelineBarrier(r.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    if (rb_wait(&r)) {
        char path[600];
        shot_path(path, sizeof path, g_frame + 1);
        write_ppm(path, r.map, (int)ext.width, (int)ext.height, fmt == VK_FORMAT_B8G8R8A8_UNORM || fmt == VK_FORMAT_B8G8R8A8_SRGB);
    }
    rb_end(&r);
}

/* Called after each present, with g_cvk.lock held. */
void cvk_diag_present(CvkTex *t) {
    diag_options();
    g_frame++;
    /* with CEREZA_SHOT_WINDOW the capture was taken before the present (cvk_diag_window) */
    if (!g_shot_window && g_shot_frame > 0 && g_frame == g_shot_frame) capture(t, g_shot_path);
    if (!g_shot_window && every_due(g_frame)) {
        char path[600];
        snprintf(path, sizeof path, "%s.%ld.ppm", g_shot_path, g_frame);
        capture(t, path);
    }
    if (g_exit_frame > 0 && g_frame > g_exit_frame) {
        if (g_dump_dir[0]) printf("cvk: texture dump: %ld textures, %ld equal to the CPU decode, %ld differ\n", g_dumped,
                                  g_dump_same, g_dump_differ);
        cvk_report(stdout);
        fflush(stdout);
        _Exit(0);
    }
}


/* level 0 / layer 0 as RGBA8 from `src` (the image's bytes: ASTC already RGBA8, else as stored) */
static int to_rgba8(const CvkTex *t, int kind, const uint8_t *src, uint8_t *rgba) {
    if (kind == 1) {
        memcpy(rgba, src, (size_t)t->width * (size_t)t->height * 4);
        return 0;
    }
    const TexFormat *f = tex_format(t->format);
    if (f && f->compressed) return tex_decode_rgba8(t->format, src, t->width, t->height, rgba);
    return tex_convert_rgba8(t->format, src, t->width, t->height, rgba);
}

/* the CPU's reference: the guest texels deswizzled (and ASTC-decoded) as cvk_up.c does, from guest memory */
static int reference(const CvkTex *t, int kind, uint8_t *bytes) {
    const TexLayout *L = &t->L;
    if (L->lvl_size[0] > t->size) return -1;
    if (kind == 0) {
        tex_deswizzle_level(L, 0, (const void *)(uintptr_t)t->addr, bytes);
        return 0;
    }
    uint8_t *blocks = malloc(L->lvl_linear_size[0]);
    if (!blocks) return -1;
    tex_deswizzle_level(L, 0, (const void *)(uintptr_t)t->addr, blocks);
    int r = tex_decode_rgba8(t->format, blocks, t->width, t->height, bytes);
    free(blocks);
    return r;
}

static void dump_compare(CvkTex *t, int kind, const uint8_t *gpu, size_t bytes) {
    uint8_t *ref = malloc(bytes);
    uint8_t *rgba = malloc((size_t)t->width * (size_t)t->height * 4);
    if (ref && rgba && reference(t, kind, ref) == 0) {
        int same = memcmp(ref, gpu, bytes) == 0;
        if (same) {
            g_dump_same++;
        } else if (g_dump_differ++ < 8) {
            LOG_W("CVK", "dump: texture %llx %dx%d fmt 0x%x: GPU copy differs from the guest texels",
                  (unsigned long long)t->addr, t->width, t->height, t->format);
        }
        if (to_rgba8(t, kind, gpu, rgba) == 0) {
            char path[700];
            snprintf(path, sizeof path, "%s/%04ld_%llx_%dx%d_f%02x%s.png", g_dump_dir, g_dumped,
                     (unsigned long long)t->addr, t->width, t->height, t->format, same ? "" : "_DIFF");
            tex_write_png(path, rgba, t->width, t->height);
        }
        g_dumped++;
    }
    free(ref);
    free(rgba);
}

static void dump(CvkTex *t, const NvnVkTexView *v) {
    int kind = cvk_up_kind(t);
    if (kind < 0 || !cvk_tex_image(t) || t->L.lvl_d[0] != 1) return;
    cvk_tex_view(t, v);
    size_t bytes = kind == 1 ? (size_t)t->width * (size_t)t->height * 4 : t->L.lvl_linear_size[0];
    Readback r;
    if (!rb_begin(&r, bytes)) return;
    int synced = cvk_tex_sync(r.cmd, t);
    if (synced) copy_level0(r.cmd, t, r.buf);
    int ok = rb_wait(&r);
    cvk_up_reset();
    if (synced && ok) dump_compare(t, kind, r.map, bytes);
    rb_end(&r);
}

void cvk_diag_texture(CvkTex *t, const NvnVkTexView *v) {
    diag_options();
    if (!g_dump_dir[0] || !t || !t->addr || g_dumped >= g_dump_max || t->filled) return;
    pthread_mutex_lock(&g_cvk.lock);
    cvk_exec_drain_locked();
    dump(t, v);
    pthread_mutex_unlock(&g_cvk.lock);
}
