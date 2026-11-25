/*
 * CerezaPC cvk — stand-in textures for sampler slots without a usable texture (none bound, or another shape than the
 * shader's sampler type): 1x1 zero texels of the right view type and numeric kind, made once and kept.
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 */
#include <string.h>

#include "cvk_draw.h"

enum { K_FLOAT, K_UINT, K_SINT, K_DEPTH, K_COUNT };
enum { T_1D, T_2D, T_3D, T_CUBE, T_1D_ARRAY, T_2D_ARRAY, T_CUBE_ARRAY, T_COUNT };

typedef struct { VkImage image; VkDeviceMemory mem; VkImageView view; } Dummy;
static Dummy g_d[T_COUNT][K_COUNT];
static VkSampler g_smp[2];

static int parse_type(const char *t, int *kind) {
    *kind = t[0] == 'u' ? K_UINT : t[0] == 'i' ? K_SINT : K_FLOAT;
    if (strstr(t, "Shadow")) *kind = K_DEPTH;
    const char *b = strstr(t, "sampler");
    b = b ? b + 7 : "2D";
    if (!strncmp(b, "CubeArray", 9)) return T_CUBE_ARRAY;
    if (!strncmp(b, "Cube", 4)) return T_CUBE;
    if (!strncmp(b, "2DArray", 7)) return T_2D_ARRAY;
    if (!strncmp(b, "1DArray", 7)) return T_1D_ARRAY;
    if (!strncmp(b, "3D", 2)) return T_3D;
    if (!strncmp(b, "1D", 2)) return T_1D;
    return T_2D;
}

/* clears the new image to zero and leaves it ready to sample (one-off submit; the caller holds g_cvk.lock) */
static void clear_image(VkImage img, int depth, uint32_t layers) {
    VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_cvk.pool,
                                      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    VkCommandBuffer cmd;
    if (vkAllocateCommandBuffers(g_cvk.dev, &ai, &cmd) != VK_SUCCESS) return;
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(cmd, &bi);
    VkImageSubresourceRange r = {depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
    VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                              .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .image = img, .subresourceRange = r};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    if (depth) {
        VkClearDepthStencilValue v = {1.0f, 0};
        vkCmdClearDepthStencilImage(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &v, 1, &r);
    } else {
        VkClearColorValue v;
        memset(&v, 0, sizeof v);
        vkCmdClearColorImage(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &v, 1, &r);
    }
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
    vkQueueSubmit(g_cvk.queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(g_cvk.queue);
    vkFreeCommandBuffers(g_cvk.dev, g_cvk.pool, 1, &cmd);
}

static int make(Dummy *d, int type, int kind) {
    static const VkFormat fmt[K_COUNT] = {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UINT, VK_FORMAT_R8G8B8A8_SINT,
                                          VK_FORMAT_D32_SFLOAT};
    static const VkImageViewType vt[T_COUNT] = {VK_IMAGE_VIEW_TYPE_1D, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_VIEW_TYPE_3D,
                                                VK_IMAGE_VIEW_TYPE_CUBE, VK_IMAGE_VIEW_TYPE_1D_ARRAY,
                                                VK_IMAGE_VIEW_TYPE_2D_ARRAY, VK_IMAGE_VIEW_TYPE_CUBE_ARRAY};
    int cube = type == T_CUBE || type == T_CUBE_ARRAY;
    uint32_t layers = cube ? 6u : 1u;
    VkImageCreateInfo ii = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0,
        .imageType = type == T_3D ? VK_IMAGE_TYPE_3D : (type == T_1D || type == T_1D_ARRAY) ? VK_IMAGE_TYPE_1D : VK_IMAGE_TYPE_2D,
        .format = fmt[kind], .extent = {1, 1, 1}, .mipLevels = 1, .arrayLayers = layers, .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
    };
    if (vkCreateImage(g_cvk.dev, &ii, NULL, &d->image) != VK_SUCCESS) return 0;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(g_cvk.dev, d->image, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size,
                               .memoryTypeIndex = cvk_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
    if (vkAllocateMemory(g_cvk.dev, &ai, NULL, &d->mem) != VK_SUCCESS) return 0;
    vkBindImageMemory(g_cvk.dev, d->image, d->mem, 0);
    clear_image(d->image, kind == K_DEPTH, layers);
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = d->image, .viewType = vt[type],
                                .format = fmt[kind],
                                .subresourceRange = {kind == K_DEPTH ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT,
                                                     0, 1, 0, layers}};
    return vkCreateImageView(g_cvk.dev, &vi, NULL, &d->view) == VK_SUCCESS;
}

VkImageView cvk_dummy_view(const char *glsl_type) {
    int kind, type = parse_type(glsl_type ? glsl_type : "sampler2D", &kind);
    Dummy *d = &g_d[type][kind];
    if (!d->view && !make(d, type, kind)) {
        LOG_W("CVK", "stand-in texture for %s could not be made", glsl_type ? glsl_type : "?");
        return VK_NULL_HANDLE;
    }
    return d->view;
}

VkSampler cvk_dummy_sampler(int shadow) {
    if (!g_smp[shadow != 0]) {
        VkSamplerCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                  .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                  .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                  .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                  .compareEnable = shadow != 0, .compareOp = VK_COMPARE_OP_LESS_OR_EQUAL};
        vkCreateSampler(g_cvk.dev, &ci, NULL, &g_smp[shadow != 0]);
    }
    return g_smp[shadow != 0];
}
