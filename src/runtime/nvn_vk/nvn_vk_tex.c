/*
 * CerezaPC NVN Vulkan 1.3 Backend — Texture Management & Uploads
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 350 lines.
 */

#include "nvn_vk_ctx.h"
#include "cereza_log.h"

VkFormat nvn_vk_map_format(int nvn_format) {
    switch (nvn_format) {
        case 0x01: return VK_FORMAT_R8_UNORM;
        case 0x09: return VK_FORMAT_R8G8_UNORM;
        case 0x25: return VK_FORMAT_R8G8B8A8_UNORM;
        case 0x26: return VK_FORMAT_R8G8B8A8_SRGB;
        case 0x2d: return VK_FORMAT_B8G8R8A8_UNORM;
        case 0x30: return VK_FORMAT_BC1_RGB_UNORM_BLOCK;
        case 0x31: return VK_FORMAT_BC1_RGB_SRGB_BLOCK;
        case 0x37: return VK_FORMAT_BC3_UNORM_BLOCK;
        case 0x38: return VK_FORMAT_BC3_SRGB_BLOCK;
        case 0x41: return VK_FORMAT_BC7_UNORM_BLOCK;
        case 0x42: return VK_FORMAT_BC7_SRGB_BLOCK;
        case 0x19: return VK_FORMAT_D32_SFLOAT;
        case 0x1a: return VK_FORMAT_D24_UNORM_S8_UINT;
        default:
            /* ASTC formats (0x47..0x54) decode to RGBA8 on desktop GPUs */
            if (nvn_format >= 0x47 && nvn_format <= 0x54) {
                return VK_FORMAT_R8G8B8A8_UNORM;
            }
            return VK_FORMAT_R8G8B8A8_UNORM;
    }
}

static uint32_t find_device_mem_type(uint32_t type_filter, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mem_props;
    vkGetPhysicalDeviceMemoryProperties(g_nvn_vk.phys_device, &mem_props);
    for (uint32_t i = 0; i < mem_props.memoryTypeCount; i++) {
        if ((type_filter & (1 << i)) && (mem_props.memoryTypes[i].propertyFlags & props) == props) {
            return i;
        }
    }
    return 0;
}

int nvn_vk_tex_init(NvnVkTexture *tex) {
    if (!g_nvn_vk.device || !tex) return 0;
    if (tex->width <= 0 || tex->height <= 0) return 0;

    tex->vk_format = nvn_vk_map_format(tex->format);
    int is_depth = (tex->vk_format == VK_FORMAT_D32_SFLOAT ||
                    tex->vk_format == VK_FORMAT_D24_UNORM_S8_UINT);

    VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                              VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    usage |= is_depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

    VkImageCreateInfo img_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = tex->vk_format,
        .extent = { (uint32_t)tex->width, (uint32_t)tex->height, 1 },
        .mipLevels = (tex->levels > 0) ? (uint32_t)tex->levels : 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };

    if (vkCreateImage(g_nvn_vk.device, &img_info, NULL, &tex->image) != VK_SUCCESS) {
        LOG_E("NVN_VK", "Failed to create texture image %dx%d", tex->width, tex->height);
        return 0;
    }

    VkMemoryRequirements mem_reqs;
    vkGetImageMemoryRequirements(g_nvn_vk.device, tex->image, &mem_reqs);

    VkMemoryAllocateInfo alloc_info = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = mem_reqs.size,
        .memoryTypeIndex = find_device_mem_type(mem_reqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };

    if (vkAllocateMemory(g_nvn_vk.device, &alloc_info, NULL, &tex->memory) != VK_SUCCESS) {
        vkDestroyImage(g_nvn_vk.device, tex->image, NULL);
        tex->image = VK_NULL_HANDLE;
        return 0;
    }

    vkBindImageMemory(g_nvn_vk.device, tex->image, tex->memory, 0);

    VkImageAspectFlags aspect = is_depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageViewCreateInfo view_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = tex->image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = tex->vk_format,
        .subresourceRange = {
            .aspectMask = aspect,
            .baseMipLevel = 0,
            .levelCount = img_info.mipLevels,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
    };

    if (vkCreateImageView(g_nvn_vk.device, &view_info, NULL, &tex->view) != VK_SUCCESS) {
        vkFreeMemory(g_nvn_vk.device, tex->memory, NULL);
        vkDestroyImage(g_nvn_vk.device, tex->image, NULL);
        tex->image = VK_NULL_HANDLE;
        tex->memory = VK_NULL_HANDLE;
        return 0;
    }

    tex->current_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return 1;
}

void nvn_vk_tex_upload(NvnVkTexture *tex) {
    if (!g_nvn_vk.device || !tex || !tex->image || !tex->guest_mem) return;
    if (!g_nvn_vk.staging_mapped) return;

    TexLayout L;
    if (!tex_layout(&L, tex->target, tex->format, tex->width, tex->height,
                   tex->depth > 0 ? tex->depth : 1, tex->levels > 0 ? tex->levels : 1,
                   tex->flags, 0, -1, -1)) {
        return;
    }

    size_t upload_bytes = 0;
    int is_astc = (tex->format >= 0x47 && tex->format <= 0x54);

    if (is_astc) {
        /* Clean CPU decoding of ASTC to pure RGBA8 */
        upload_bytes = (size_t)tex->width * tex->height * 4;
        if (upload_bytes > g_nvn_vk.staging_size) return;

        if ((tex->flags & 1) == 0 && L.lvl_linear_size[0] > 0) {
            void *deswiz = malloc(L.lvl_linear_size[0]);
            if (deswiz) {
                tex_deswizzle_level(&L, 0, tex->guest_mem, deswiz);
                tex_decode_rgba8(tex->format, deswiz, tex->width, tex->height, g_nvn_vk.staging_mapped);
                free(deswiz);
            }
        } else {
            tex_decode_rgba8(tex->format, tex->guest_mem, tex->width, tex->height, g_nvn_vk.staging_mapped);
        }
    } else if ((tex->flags & 1) == 0 && L.lvl_linear_size[0] > 0) {
        /* Tegra Block-Linear: deswizzle to standard linear */
        upload_bytes = L.lvl_linear_size[0];
        if (upload_bytes > g_nvn_vk.staging_size) return;
        tex_deswizzle_level(&L, 0, tex->guest_mem, g_nvn_vk.staging_mapped);
    } else {
        /* Pitch-linear or raw data */
        upload_bytes = (size_t)tex->width * tex->height * 4;
        if (upload_bytes > g_nvn_vk.staging_size) return;
        memcpy(g_nvn_vk.staging_mapped, tex->guest_mem, upload_bytes);
    }

    /* Record one-shot copy command */
    VkCommandBuffer cmd = g_nvn_vk.present_cmd;
    vkWaitForFences(g_nvn_vk.device, 1, &g_nvn_vk.present_fence, VK_TRUE, UINT64_MAX);
    vkResetFences(g_nvn_vk.device, 1, &g_nvn_vk.present_fence);
    vkResetCommandBuffer(cmd, 0);

    VkCommandBufferBeginInfo begin_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    vkBeginCommandBuffer(cmd, &begin_info);

    VkImageMemoryBarrier to_dst = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .oldLayout = tex->current_layout,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = tex->image,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
        .srcAccessMask = 0,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
    };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, NULL, 0, NULL, 1, &to_dst);

    VkBufferImageCopy region = {
        .bufferOffset = 0,
        .bufferRowLength = 0,
        .bufferImageHeight = 0,
        .imageSubresource = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .mipLevel = 0,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
        .imageOffset = {0, 0, 0},
        .imageExtent = { (uint32_t)tex->width, (uint32_t)tex->height, 1 },
    };
    vkCmdCopyBufferToImage(cmd, g_nvn_vk.staging_buf, tex->image,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    VkImageMemoryBarrier to_shader = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = tex->image,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
    };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, NULL, 0, NULL, 1, &to_shader);

    vkEndCommandBuffer(cmd);

    VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &cmd,
    };
    vkQueueSubmit(g_nvn_vk.graphics_queue, 1, &submit, g_nvn_vk.present_fence);
    vkWaitForFences(g_nvn_vk.device, 1, &g_nvn_vk.present_fence, VK_TRUE, UINT64_MAX);

    tex->current_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    tex->upload_gen++;
}

void nvn_vk_tex_destroy(NvnVkTexture *tex) {
    if (!g_nvn_vk.device || !tex) return;
    if (tex->view) {
        vkDestroyImageView(g_nvn_vk.device, tex->view, NULL);
        tex->view = VK_NULL_HANDLE;
    }
    if (tex->image) {
        vkDestroyImage(g_nvn_vk.device, tex->image, NULL);
        tex->image = VK_NULL_HANDLE;
    }
    if (tex->memory) {
        vkFreeMemory(g_nvn_vk.device, tex->memory, NULL);
        tex->memory = VK_NULL_HANDLE;
    }
}
