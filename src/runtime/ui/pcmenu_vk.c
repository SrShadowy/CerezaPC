/*
 * CerezaPC — presenting the PC menu's pixels and the info overlay on a Vulkan swapchain image (see pcmenu_vk.h).
 *
 * The pixels (BGRA) go through a host-visible buffer into a device image that is blitted onto the swapchain image. Each
 * source has a slot of its own (0: the menu's panel, 1: the info overlay); a slot's image is uploaded again only when
 * its picture changes (its generation) and replaced when its size does.
 */
#include <stdint.h>
#include <string.h>

#include "cereza_log.h"
#include "pcmenu_vk.h"

int pcmenu_panel_size(int W, int H, int r[4], unsigned *gen);
void pcmenu_panel_read(void *dst, int w, int h);

typedef struct {
    VkDevice dev;
    VkImage image;
    VkDeviceMemory image_mem;
    VkBuffer buf;
    VkDeviceMemory buf_mem;
    void *map;
    uint32_t w, h;
    unsigned gen;                                                   /* the picture now in the image */
} Slot;

enum { SLOT_PANEL, SLOT_OVERLAY, SLOT_COUNT };
static Slot g_slot[SLOT_COUNT];

static uint32_t memory_type(const PcmVk *vk, uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(vk->gpu, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    }
    return UINT32_MAX;
}

static void release(Slot *s) {
    if (s->map) vkUnmapMemory(s->dev, s->buf_mem);
    if (s->buf) vkDestroyBuffer(s->dev, s->buf, NULL);
    if (s->buf_mem) vkFreeMemory(s->dev, s->buf_mem, NULL);
    if (s->image) vkDestroyImage(s->dev, s->image, NULL);
    if (s->image_mem) vkFreeMemory(s->dev, s->image_mem, NULL);
    s->map = NULL;
    s->buf = VK_NULL_HANDLE;
    s->buf_mem = s->image_mem = VK_NULL_HANDLE;
    s->image = VK_NULL_HANDLE;
    s->w = s->h = 0;
}

/* The staging buffer and image of a slot for a w x h picture; replaced when the size changes (the menu <-> the hint). */
static int make(Slot *s, const PcmVk *vk, uint32_t w, uint32_t h) {
    if (s->image && s->dev == vk->dev && s->w == w && s->h == h) return 1;
    if (s->dev) vkQueueWaitIdle(vk->queue);                         /* the old image may be in the last present */
    release(s);
    s->dev = vk->dev;
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = (VkDeviceSize)w * h * 4,
                             .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                            .format = VK_FORMAT_B8G8R8A8_UNORM, .extent = {w, h, 1}, .mipLevels = 1, .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
    if (vkCreateBuffer(vk->dev, &bi, NULL, &s->buf) != VK_SUCCESS) return 0;
    if (vkCreateImage(vk->dev, &ii, NULL, &s->image) != VK_SUCCESS) return 0;
    VkMemoryRequirements rb, ri;
    vkGetBufferMemoryRequirements(vk->dev, s->buf, &rb);
    vkGetImageMemoryRequirements(vk->dev, s->image, &ri);
    uint32_t tb = memory_type(vk, rb.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    uint32_t ti = memory_type(vk, ri.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (tb == UINT32_MAX || ti == UINT32_MAX) {
        LOG_E("PCMENU", "no memory type for a staging buffer or image of the menu or the overlay");
        return 0;
    }
    VkMemoryAllocateInfo ab = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = rb.size, .memoryTypeIndex = tb};
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = ri.size, .memoryTypeIndex = ti};
    if (vkAllocateMemory(vk->dev, &ab, NULL, &s->buf_mem) != VK_SUCCESS) return 0;
    if (vkAllocateMemory(vk->dev, &ai, NULL, &s->image_mem) != VK_SUCCESS) return 0;
    vkBindBufferMemory(vk->dev, s->buf, s->buf_mem, 0);
    vkBindImageMemory(vk->dev, s->image, s->image_mem, 0);
    if (vkMapMemory(vk->dev, s->buf_mem, 0, VK_WHOLE_SIZE, 0, &s->map) != VK_SUCCESS) return 0;
    s->w = w;
    s->h = h;
    s->gen = ~0u;
    return 1;
}

static void barrier(VkCommandBuffer cmd, VkImage img, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                              .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                              .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                              .oldLayout = from, .newLayout = to,
                              .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .image = img, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &b);
}

/* Only a rectangle with pixels that fits inside the window is copied. */
static int rect_ok(const int r[4], VkExtent2D ext) {
    return r[0] >= 0 && r[1] >= 0 && r[2] > 0 && r[3] > 0 && r[0] + r[2] <= (int)ext.width && r[1] + r[3] <= (int)ext.height;
}

/* The slot's buffer (already filled) into its image, ready to be read. */
static void upload(Slot *s, VkCommandBuffer cmd) {
    barrier(cmd, s->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy up = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {s->w, s->h, 1}};
    vkCmdCopyBufferToImage(cmd, s->buf, s->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &up);
    barrier(cmd, s->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
}

/* The slot's image onto dst at (x, y); dst is in TRANSFER_DST layout and stays in it. A blit, so the swapchain's format may differ. */
static void place(const Slot *s, VkCommandBuffer cmd, VkImage dst, int x, int y) {
    barrier(cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);   /* after the picture's blit */
    VkImageBlit blit = {
        .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .srcOffsets = {{0, 0, 0}, {(int32_t)s->w, (int32_t)s->h, 1}},
        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .dstOffsets = {{x, y, 0}, {x + (int32_t)s->w, y + (int32_t)s->h, 1}},
    };
    vkCmdBlitImage(cmd, s->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
}

int pcmenu_vk_record(const PcmVk *vk, VkCommandBuffer cmd, VkImage dst, VkExtent2D ext) {
    if (!pcmenu_kind()) return 0;
    int r[4];
    unsigned gen = 0;
    if (!pcmenu_panel_size((int)ext.width, (int)ext.height, r, &gen) || !rect_ok(r, ext)) return 0;
    Slot *s = &g_slot[SLOT_PANEL];
    if (!make(s, vk, (uint32_t)r[2], (uint32_t)r[3])) return 0;
    if (gen != s->gen) {                                            /* a new picture: into the buffer, then the image */
        pcmenu_panel_read(s->map, r[2], r[3]);
        upload(s, cmd);
        s->gen = gen;
    }
    place(s, cmd, dst, r[0], r[1]);
    return 1;
}

int pcmenu_vk_overlay(const PcmVk *vk, VkCommandBuffer cmd, VkImage dst, VkExtent2D ext, const PcmOverlay *o) {
    int r[4] = {o->x, o->y, o->w, o->h};
    if (!o->bgra || !rect_ok(r, ext)) return 0;
    Slot *s = &g_slot[SLOT_OVERLAY];
    if (!make(s, vk, (uint32_t)o->w, (uint32_t)o->h)) return 0;
    if (o->gen != s->gen) {
        memcpy(s->map, o->bgra, (size_t)o->w * o->h * 4);
        upload(s, cmd);
        s->gen = o->gen;
    }
    place(s, cmd, dst, o->x, o->y);
    return 1;
}
