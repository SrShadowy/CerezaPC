/*
 * CerezaPC NVN Vulkan 1.3 Backend — Swapchain & Presentation
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 300 lines.
 */

#include "nvn_vk_ctx.h"
#include "cereza_log.h"

int nvn_vk_swapchain_init(int width, int height) {
    if (!g_nvn_vk.device || !g_nvn_vk.sdl_window) return 0;

    if (!g_nvn_vk.surface) {
        if (!SDL_Vulkan_CreateSurface(g_nvn_vk.sdl_window, g_nvn_vk.instance, NULL, &g_nvn_vk.surface)) {
            LOG_E("NVN_VK", "Failed to create SDL3 Vulkan surface: %s", SDL_GetError());
            return 0;
        }
    }

    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_nvn_vk.phys_device, g_nvn_vk.surface, &caps);

    uint32_t fmt_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_nvn_vk.phys_device, g_nvn_vk.surface, &fmt_count, NULL);
    VkSurfaceFormatKHR *formats = malloc(fmt_count * sizeof(VkSurfaceFormatKHR));
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_nvn_vk.phys_device, g_nvn_vk.surface, &fmt_count, formats);

    VkSurfaceFormatKHR chosen_fmt = formats[0];
    for (uint32_t i = 0; i < fmt_count; i++) {
        if ((formats[i].format == VK_FORMAT_B8G8R8A8_UNORM || formats[i].format == VK_FORMAT_R8G8B8A8_UNORM) &&
            formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen_fmt = formats[i];
            break;
        }
    }
    free(formats);
    g_nvn_vk.swap_format = chosen_fmt.format;

    VkExtent2D extent = { (uint32_t)width, (uint32_t)height };
    if (caps.currentExtent.width != UINT32_MAX) {
        extent = caps.currentExtent;
    }
    g_nvn_vk.swap_extent = extent;

    uint32_t img_count = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && img_count > caps.maxImageCount) {
        img_count = caps.maxImageCount;
    }

    VkSwapchainCreateInfoKHR sc_info = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = g_nvn_vk.surface,
        .minImageCount = img_count,
        .imageFormat = chosen_fmt.format,
        .imageColorSpace = chosen_fmt.colorSpace,
        .imageExtent = extent,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .presentMode = VK_PRESENT_MODE_FIFO_KHR,
        .clipped = VK_TRUE,
    };

    if (vkCreateSwapchainKHR(g_nvn_vk.device, &sc_info, NULL, &g_nvn_vk.swapchain) != VK_SUCCESS) {
        LOG_E("NVN_VK", "Failed to create Vulkan swapchain");
        return 0;
    }

    vkGetSwapchainImagesKHR(g_nvn_vk.device, g_nvn_vk.swapchain, &g_nvn_vk.swap_count, NULL);
    if (g_nvn_vk.swap_count > 8) g_nvn_vk.swap_count = 8;
    vkGetSwapchainImagesKHR(g_nvn_vk.device, g_nvn_vk.swapchain, &g_nvn_vk.swap_count, g_nvn_vk.swap_images);

    for (uint32_t i = 0; i < g_nvn_vk.swap_count; i++) {
        VkImageViewCreateInfo v_info = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = g_nvn_vk.swap_images[i],
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = g_nvn_vk.swap_format,
            .components = {
                VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY
            },
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
        };
        vkCreateImageView(g_nvn_vk.device, &v_info, NULL, &g_nvn_vk.swap_views[i]);
    }

    /* Presentation sync primitives */
    VkSemaphoreCreateInfo sem_info = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkFenceCreateInfo fence_info = {
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
        .flags = VK_FENCE_CREATE_SIGNALED_BIT,
    };
    vkCreateSemaphore(g_nvn_vk.device, &sem_info, NULL, &g_nvn_vk.sem_image_avail);
    vkCreateSemaphore(g_nvn_vk.device, &sem_info, NULL, &g_nvn_vk.sem_render_done);
    vkCreateFence(g_nvn_vk.device, &fence_info, NULL, &g_nvn_vk.present_fence);

    /* Allocate command buffer for blit/presentation */
    VkCommandBufferAllocateInfo cb_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = g_nvn_vk.cmd_pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    vkAllocateCommandBuffers(g_nvn_vk.device, &cb_info, &g_nvn_vk.present_cmd);

    LOG_I("NVN_VK", "Vulkan swapchain ready (%ux%u, format %d, %u images)",
        extent.width, extent.height, g_nvn_vk.swap_format, g_nvn_vk.swap_count);
    return 1;
}

void nvn_vk_swapchain_destroy(void) {
    if (!g_nvn_vk.device) return;

    if (g_nvn_vk.sem_image_avail) vkDestroySemaphore(g_nvn_vk.device, g_nvn_vk.sem_image_avail, NULL);
    if (g_nvn_vk.sem_render_done) vkDestroySemaphore(g_nvn_vk.device, g_nvn_vk.sem_render_done, NULL);
    if (g_nvn_vk.present_fence)   vkDestroyFence(g_nvn_vk.device, g_nvn_vk.present_fence, NULL);

    for (uint32_t i = 0; i < g_nvn_vk.swap_count; i++) {
        if (g_nvn_vk.swap_views[i]) {
            vkDestroyImageView(g_nvn_vk.device, g_nvn_vk.swap_views[i], NULL);
        }
    }
    if (g_nvn_vk.swapchain) {
        vkDestroySwapchainKHR(g_nvn_vk.device, g_nvn_vk.swapchain, NULL);
        g_nvn_vk.swapchain = VK_NULL_HANDLE;
    }
}

static void transition_image(VkCommandBuffer cmd, VkImage img, VkImageLayout old_l, VkImageLayout new_l) {
    VkImageMemoryBarrier barrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .oldLayout = old_l,
        .newLayout = new_l,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = img,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
    };

    VkPipelineStageFlags src_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkPipelineStageFlags dst_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;

    if (old_l == VK_IMAGE_LAYOUT_UNDEFINED && new_l == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        src_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    } else if (old_l == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && new_l == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = 0;
        src_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dst_stage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    }

    vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, &barrier);
}

void nvn_vk_present_texture(NvnVkWindow *win, int tex_idx) {
    if (!g_nvn_vk.swapchain || !win) return;
    if (tex_idx < 0 || tex_idx >= win->count) return;

    NvnVkTexture *src_tex = win->textures[tex_idx];
    if (!src_tex || !src_tex->image) return;

    vkWaitForFences(g_nvn_vk.device, 1, &g_nvn_vk.present_fence, VK_TRUE, UINT64_MAX);
    vkResetFences(g_nvn_vk.device, 1, &g_nvn_vk.present_fence);

    uint32_t image_idx = 0;
    VkResult res = vkAcquireNextImageKHR(g_nvn_vk.device, g_nvn_vk.swapchain, UINT64_MAX,
                                        g_nvn_vk.sem_image_avail, VK_NULL_HANDLE, &image_idx);
    if (res == VK_ERROR_OUT_OF_DATE_KHR || res == VK_SUBOPTIMAL_KHR) {
        int pw = 1280, ph = 720;
        SDL_GetWindowSizeInPixels(g_nvn_vk.sdl_window, &pw, &ph);
        nvn_vk_swapchain_destroy();
        nvn_vk_swapchain_init(pw, ph);
        return;
    }

    VkCommandBuffer cmd = g_nvn_vk.present_cmd;
    vkResetCommandBuffer(cmd, 0);

    VkCommandBufferBeginInfo b_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    vkBeginCommandBuffer(cmd, &b_info);

    /* Transition swapchain image for blit */
    transition_image(cmd, g_nvn_vk.swap_images[image_idx],
                     VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

    /* Transition src texture to transfer src */
    transition_image(cmd, src_tex->image,
                     src_tex->current_layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);

    /* Clean bilinear blit scaling 1280x720 to swapchain window */
    VkImageBlit blit = {
        .srcSubresource = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .layerCount = 1,
        },
        .srcOffsets[0] = { 0, 0, 0 },
        .srcOffsets[1] = { src_tex->width, src_tex->height, 1 },
        .dstSubresource = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .layerCount = 1,
        },
        .dstOffsets[0] = { 0, 0, 0 },
        .dstOffsets[1] = { (int32_t)g_nvn_vk.swap_extent.width, (int32_t)g_nvn_vk.swap_extent.height, 1 },
    };

    vkCmdBlitImage(cmd, src_tex->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   g_nvn_vk.swap_images[image_idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   1, &blit, VK_FILTER_LINEAR);

    /* Transition swapchain image to present layout */
    transition_image(cmd, g_nvn_vk.swap_images[image_idx],
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);

    /* Transition src texture back to attachment */
    transition_image(cmd, src_tex->image,
                     VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    src_tex->current_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    vkEndCommandBuffer(cmd);

    VkPipelineStageFlags wait_stages[] = { VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT };
    VkSubmitInfo sub_info = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &g_nvn_vk.sem_image_avail,
        .pWaitDstStageMask = wait_stages,
        .commandBufferCount = 1,
        .pCommandBuffers = &cmd,
        .signalSemaphoreCount = 1,
        .pSignalSemaphores = &g_nvn_vk.sem_render_done,
    };
    vkQueueSubmit(g_nvn_vk.graphics_queue, 1, &sub_info, g_nvn_vk.present_fence);

    VkPresentInfoKHR pres_info = {
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &g_nvn_vk.sem_render_done,
        .swapchainCount = 1,
        .pSwapchains = &g_nvn_vk.swapchain,
        .pImageIndices = &image_idx,
    };
    vkQueuePresentKHR(g_nvn_vk.graphics_queue, &pres_info);
}
