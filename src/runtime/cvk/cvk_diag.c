/*
 * CerezaPC cvk — test tools at the present (the same variables as the Eden bridge, so runs compare 1:1):
 *   CEREZA_SHOT_FRAME=N        one capture of presented frame N to CEREZA_SHOT_PATH (default /tmp/cereza_shot.ppm)
 *   CEREZA_SHOT_EVERY=N        one capture every N frames, to <CEREZA_SHOT_PATH>.<frame>.ppm
 *   CEREZA_EXIT_FRAME=N        the run ends after frame N
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cvk_internal.h"

static int g_shot_frame = -1, g_shot_every, g_exit_frame;
static char g_shot_path[512];
static long g_frame;

static void diag_options(void) {
    if (g_shot_frame != -1) return;
    const char *e = getenv("CEREZA_SHOT_FRAME");
    g_shot_frame = e && *e ? atoi(e) : 0;
    e = getenv("CEREZA_SHOT_EVERY");
    g_shot_every = e && *e ? atoi(e) : 0;
    e = getenv("CEREZA_EXIT_FRAME");
    g_exit_frame = e && *e ? atoi(e) : 0;
    e = getenv("CEREZA_SHOT_PATH");
    snprintf(g_shot_path, sizeof g_shot_path, "%s", e && *e ? e : "/tmp/cereza_shot.ppm");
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

/* Copies level 0 of the window texture to the host and writes it (rare: waits for the queue). */
static void capture(CvkTex *t, const char *path) {
    int bgra = t->vkformat == VK_FORMAT_B8G8R8A8_UNORM || t->vkformat == VK_FORMAT_B8G8R8A8_SRGB;
    int rgba = t->vkformat == VK_FORMAT_R8G8B8A8_UNORM || t->vkformat == VK_FORMAT_R8G8B8A8_SRGB;
    if (!t->image || (!bgra && !rgba)) return;
    VkDeviceSize size = (VkDeviceSize)t->width * (VkDeviceSize)t->height * 4;
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
                             .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VkBuffer buf;
    if (vkCreateBuffer(g_cvk.dev, &bi, NULL, &buf) != VK_SUCCESS) return;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(g_cvk.dev, buf, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size,
                               .memoryTypeIndex = cvk_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
    VkDeviceMemory mem;
    if (vkAllocateMemory(g_cvk.dev, &ai, NULL, &mem) != VK_SUCCESS) {
        vkDestroyBuffer(g_cvk.dev, buf, NULL);
        return;
    }
    vkBindBufferMemory(g_cvk.dev, buf, mem, 0);
    VkCommandBufferAllocateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_cvk.pool,
                                      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    VkCommandBuffer cmd;
    vkAllocateCommandBuffers(g_cvk.dev, &ci, &cmd);
    VkCommandBufferBeginInfo b = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                  .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(cmd, &b);
    cvk_tex_layout(cmd, t, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy r = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                           .imageExtent = {(uint32_t)t->width, (uint32_t)t->height, 1}};
    vkCmdCopyImageToBuffer(cmd, t->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &r);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
    vkQueueSubmit(g_cvk.queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(g_cvk.queue);
    void *p = NULL;
    if (vkMapMemory(g_cvk.dev, mem, 0, size, 0, &p) == VK_SUCCESS) {
        write_ppm(path, p, t->width, t->height, bgra);
        vkUnmapMemory(g_cvk.dev, mem);
    }
    vkFreeCommandBuffers(g_cvk.dev, g_cvk.pool, 1, &cmd);
    vkFreeMemory(g_cvk.dev, mem, NULL);
    vkDestroyBuffer(g_cvk.dev, buf, NULL);
}

/* Called after each present, with g_cvk.lock held. */
void cvk_diag_present(CvkTex *t) {
    diag_options();
    g_frame++;
    if (g_shot_frame > 0 && g_frame == g_shot_frame) capture(t, g_shot_path);
    if (g_shot_every > 0 && g_frame % g_shot_every == 0) {
        char path[600];
        snprintf(path, sizeof path, "%s.%ld.ppm", g_shot_path, g_frame);
        capture(t, path);
    }
    if (g_exit_frame > 0 && g_frame > g_exit_frame) {
        fflush(stdout);
        _Exit(0);
    }
}
