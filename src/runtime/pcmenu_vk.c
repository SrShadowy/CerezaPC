/*
 * CerezaPC — presenting the PC menu's pixels on a Vulkan swapchain image (see pcmenu_vk.h).
 *
 * The panel's pixels (BGRA, premultiplied over an opaque ground) go through a host-visible buffer into a device image
 * that is copied onto the swapchain image. The upload happens only when pcmenu.c reports a new picture (its generation).
 */
#include <stdint.h>

#include "cereza_log.h"
#include "pcmenu_vk.h"

int pcmenu_panel_size(int W, int H, int r[4], unsigned *gen);
void pcmenu_panel_read(void *dst, int w, int h);

static struct {
    VkDevice dev;
    VkImage image;
    VkDeviceMemory image_mem;
    VkBuffer buf;
    VkDeviceMemory buf_mem;
    void *map;
    uint32_t w, h;
    unsigned gen;                                                   /* the picture now in the image */
} g;

static uint32_t memory_type(const PcmVk *vk, uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(vk->gpu, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    }
    return UINT32_MAX;
}

static void release(void) {
    if (g.map) vkUnmapMemory(g.dev, g.buf_mem);
    if (g.buf) vkDestroyBuffer(g.dev, g.buf, NULL);
    if (g.buf_mem) vkFreeMemory(g.dev, g.buf_mem, NULL);
    if (g.image) vkDestroyImage(g.dev, g.image, NULL);
    if (g.image_mem) vkFreeMemory(g.dev, g.image_mem, NULL);
    g.map = NULL;
    g.buf = VK_NULL_HANDLE;
    g.buf_mem = g.image_mem = VK_NULL_HANDLE;
    g.image = VK_NULL_HANDLE;
    g.w = g.h = 0;
}

/* The staging buffer and image for a w x h panel; replaced when the size changes (the menu <-> the hint). */
static int make(const PcmVk *vk, uint32_t w, uint32_t h) {
    if (g.image && g.dev == vk->dev && g.w == w && g.h == h) return 1;
    if (g.dev) vkQueueWaitIdle(vk->queue);                          /* the old image may be in the last present */
    release();
    g.dev = vk->dev;
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = (VkDeviceSize)w * h * 4,
                             .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                            .format = VK_FORMAT_B8G8R8A8_UNORM, .extent = {w, h, 1}, .mipLevels = 1, .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
    if (vkCreateBuffer(vk->dev, &bi, NULL, &g.buf) != VK_SUCCESS) return 0;
    if (vkCreateImage(vk->dev, &ii, NULL, &g.image) != VK_SUCCESS) return 0;
    VkMemoryRequirements rb, ri;
    vkGetBufferMemoryRequirements(vk->dev, g.buf, &rb);
    vkGetImageMemoryRequirements(vk->dev, g.image, &ri);
    uint32_t tb = memory_type(vk, rb.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    uint32_t ti = memory_type(vk, ri.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    if (tb == UINT32_MAX || ti == UINT32_MAX) {
        LOG_E("PCMENU", "no memory type for the panel's staging buffer or image");
        return 0;
    }

    VkMemoryAllocateInfo ab = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = rb.size, .memoryTypeIndex = tb};
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = ri.size, .memoryTypeIndex = ti};
    
    if (vkAllocateMemory(vk->dev, &ab, NULL, &g.buf_mem) != VK_SUCCESS)
        return 0;
    
    if (vkAllocateMemory(vk->dev, &ai, NULL, &g.image_mem) != VK_SUCCESS)
        return 0;
    
    vkBindBufferMemory(vk->dev, g.buf, g.buf_mem, 0);
    vkBindImageMemory(vk->dev, g.image, g.image_mem, 0);
    
    if (vkMapMemory(vk->dev, g.buf_mem, 0, VK_WHOLE_SIZE, 0, &g.map) != VK_SUCCESS)
        return 0;
    
    g.w = w;
    g.h = h;
    g.gen = ~0u;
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

/* Only the panel's rectangle fits inside the window, and only a rectangle with pixels is copied. */
static int rect_ok(const int r[4], VkExtent2D ext) 
{
    return r[0] >= 0 && r[1] >= 0 && r[2] > 0 && r[3] > 0 && r[0] + 
           r[2] <= (int)ext.width && r[1] + r[3] <= (int)ext.height;
}

int pcmenu_vk_record(const PcmVk *vk, VkCommandBuffer cmd, VkImage dst, VkExtent2D ext) {
    if (!pcmenu_kind())
        return 0;
    

    int r[4];
    
    unsigned gen = 0;

    if (!pcmenu_panel_size((int)ext.width, (int)ext.height, r, &gen) || !rect_ok(r, ext)) 
        return 0;

    if (!make(vk, (uint32_t)r[2], (uint32_t)r[3])) 
        return 0;

    if (gen != g.gen) {                                             /* a new picture: into the buffer, then the image */
        pcmenu_panel_read(g.map, r[2], r[3]);
        barrier(cmd, g.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy up = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {(uint32_t)r[2], (uint32_t)r[3], 1}};
        vkCmdCopyBufferToImage(cmd, g.buf, g.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &up);
        barrier(cmd, g.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        g.gen = gen;
    }

    barrier(cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);   /* after the picture's blit */
   
    VkImageBlit blit = {
        .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .srcOffsets = {{0, 0, 0}, {r[2], r[3], 1}},
        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .dstOffsets = {{r[0], r[1], 0}, {r[0] + r[2], r[1] + r[3], 1}},
    };
    vkCmdBlitImage(cmd, g.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   1, &blit, VK_FILTER_NEAREST);
    
    return 1;
}
