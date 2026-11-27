/*
 * CerezaPC cvk — the first-start screen while shaders are made (the screen itself is pcmenu.c's draw_prep: not changed).
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * At each present: when a batch of at least CVK_PREP_FROM stages is waiting for the workers (a cold cache), the window
 * shows pcmenu's screen with the batch's progress instead of the game's picture, until the workers are idle. With the
 * stages in the disk cache the batch is done before it gets that large and the screen does not appear.
 * The batch counts the pipeline libraries made ahead for those stages too (cvk_gpl.c), so the game does not start
 * compiling pipeline parts at its first draws; their own cache is the driver's (RADV: ~/.cache/mesa_shader_cache).
 * The screen's pixels (BGRA, the window's size) go through a host-visible buffer into an image that is blitted.
 */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cvk_sh.h"

#define CVK_PREP_FROM 200           /* stages waiting before the screen is shown */

void pcmenu_prep_show(int pct, long long done, long long total, int eta, int reading, const char *info);
void pcmenu_prep_hide(void);
int pcmenu_panel_size(int W, int H, int r[4], unsigned *gen);
void pcmenu_panel_read(void *dst, int w, int h);

static struct {
    int on;
    long base;                      /* stages done when the batch began */
    double t0;
    VkImage image;
    VkDeviceMemory image_mem;
    VkBuffer buf;
    VkDeviceMemory buf_mem;
    void *map;
    VkExtent2D ext;
    unsigned gen;
} g_p;

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void release(void) {
    if (g_p.map) vkUnmapMemory(g_cvk.dev, g_p.buf_mem);
    if (g_p.buf) vkDestroyBuffer(g_cvk.dev, g_p.buf, NULL);
    if (g_p.buf_mem) vkFreeMemory(g_cvk.dev, g_p.buf_mem, NULL);
    if (g_p.image) vkDestroyImage(g_cvk.dev, g_p.image, NULL);
    if (g_p.image_mem) vkFreeMemory(g_cvk.dev, g_p.image_mem, NULL);
    g_p.map = NULL;
    g_p.buf = VK_NULL_HANDLE;
    g_p.buf_mem = g_p.image_mem = VK_NULL_HANDLE;
    g_p.image = VK_NULL_HANDLE;
    g_p.ext.width = g_p.ext.height = 0;
}

static int make(VkExtent2D ext) {
    if (g_p.image && g_p.ext.width == ext.width && g_p.ext.height == ext.height) return 1;
    vkQueueWaitIdle(g_cvk.queue);                        /* the old image may be in the last present */
    release();
    VkDeviceSize size = (VkDeviceSize)ext.width * ext.height * 4;
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
                             .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                            .format = VK_FORMAT_B8G8R8A8_UNORM, .extent = {ext.width, ext.height, 1}, .mipLevels = 1,
                            .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
    if (vkCreateBuffer(g_cvk.dev, &bi, NULL, &g_p.buf) != VK_SUCCESS) return 0;
    if (vkCreateImage(g_cvk.dev, &ii, NULL, &g_p.image) != VK_SUCCESS) return 0;
    VkMemoryRequirements rb, ri;
    vkGetBufferMemoryRequirements(g_cvk.dev, g_p.buf, &rb);
    vkGetImageMemoryRequirements(g_cvk.dev, g_p.image, &ri);
    VkMemoryAllocateInfo ab = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = rb.size,
                               .memoryTypeIndex = cvk_memory_type(rb.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = ri.size,
                               .memoryTypeIndex = cvk_memory_type(ri.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
    if (vkAllocateMemory(g_cvk.dev, &ab, NULL, &g_p.buf_mem) != VK_SUCCESS) return 0;
    if (vkAllocateMemory(g_cvk.dev, &ai, NULL, &g_p.image_mem) != VK_SUCCESS) return 0;
    vkBindBufferMemory(g_cvk.dev, g_p.buf, g_p.buf_mem, 0);
    vkBindImageMemory(g_cvk.dev, g_p.image, g_p.image_mem, 0);
    if (vkMapMemory(g_cvk.dev, g_p.buf_mem, 0, VK_WHOLE_SIZE, 0, &g_p.map) != VK_SUCCESS) return 0;
    g_p.ext = ext;
    g_p.gen = ~0u;
    return 1;
}

static void barrier(VkCommandBuffer cmd, VkImage img, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                              .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                              .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                              .oldLayout = from, .newLayout = to,
                              .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .image = img, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL,
                         1, &b);
}

/* the batch's numbers to pcmenu: 1 while the screen is to be shown */
static int update(void) {
    long done, total, lib_done, lib_total;
    cvk_shq_progress(&done, &total);
    cvk_gpl_progress(&lib_done, &lib_total);     /* pipeline libraries made ahead (cvk_gpl.c): part of the batch */
    done += lib_done;
    total += lib_total;
    long waiting = total - done;
    if (!g_p.on && waiting >= CVK_PREP_FROM) {
        g_p.on = 1;
        g_p.base = done;
        g_p.t0 = now_s();
        LOG_I("CVK", "shader preparation screen: %ld stages waiting", waiting);
    }
    if (!g_p.on) return 0;
    if (waiting <= 0) {
        g_p.on = 0;
        pcmenu_prep_hide();
        LOG_I("CVK", "shader preparation done: %ld stages in %.1f s", done - g_p.base, now_s() - g_p.t0);
        return 0;
    }
    long batch = total - g_p.base, got = done - g_p.base;
    double t = now_s() - g_p.t0;
    int eta = got > 16 && t > 1.0 ? (int)((double)(batch - got) * t / (double)got) : -1;
    pcmenu_prep_show(batch ? (int)(got * 100 / batch) : 0, got, batch, eta, 0, "");
    return 1;
}

/* CVK_PREP_SHOT=<path>: the screen as shown, once, when the batch is half done (a PPM; for tests) */
static void shot(VkExtent2D ext) {
    static int taken;
    const char *path = getenv("CVK_PREP_SHOT");
    long done, total, lib_done, lib_total;
    cvk_shq_progress(&done, &total);
    cvk_gpl_progress(&lib_done, &lib_total);
    done += lib_done;
    total += lib_total;
    if (taken || !path || !path[0] || (done - g_p.base) * 2 < total - g_p.base) return;
    FILE *f = fopen(path, "wb");
    if (!f) return;
    taken = 1;
    fprintf(f, "P6\n%u %u\n255\n", ext.width, ext.height);
    const uint8_t *px = g_p.map;
    for (size_t i = 0; i < (size_t)ext.width * ext.height; i++) {
        uint8_t rgb[3] = {px[i * 4 + 2], px[i * 4 + 1], px[i * 4]};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

/* Called by the present (cvk_swap.c) with g_cvk.lock held; dst is in TRANSFER_DST layout. */
int cvk_prep_record(VkCommandBuffer cmd, VkImage dst, VkExtent2D ext) {
    if (!update() || !make(ext)) return 0;
    int r[4];
    unsigned gen = 0;
    if (!pcmenu_panel_size((int)ext.width, (int)ext.height, r, &gen) || r[2] != (int)ext.width ||
        r[3] != (int)ext.height) {
        return 0;
    }
    if (gen != g_p.gen) {                                /* a new picture: into the buffer, then the image */
        pcmenu_panel_read(g_p.map, (int)ext.width, (int)ext.height);
        shot(ext);
        barrier(cmd, g_p.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy c = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {ext.width, ext.height, 1}};
        vkCmdCopyBufferToImage(cmd, g_p.buf, g_p.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        barrier(cmd, g_p.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        g_p.gen = gen;
    }
    /* Blit handles R/B channel conversion when the swapchain uses RGBA8 instead of BGRA8. */
    VkImageBlit blit = {
        .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .srcOffsets = {{0, 0, 0}, {(int32_t)ext.width, (int32_t)ext.height, 1}},
        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .dstOffsets = {{0, 0, 0}, {(int32_t)ext.width, (int32_t)ext.height, 1}},
    };
    vkCmdBlitImage(cmd, g_p.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   1, &blit, VK_FILTER_NEAREST);
    return 1;
}

int cvk_prep_active(void) { return g_p.on; }
