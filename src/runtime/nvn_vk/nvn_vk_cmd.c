/*
 * CerezaPC NVN Vulkan 1.3 Backend — Command Buffer & Dynamic Rendering
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 350 lines.
 */

#include "nvn_vk_ctx.h"
#include "cereza_log.h"

void nvn_vk_cmd_begin(NvnVkCmdBuf *c) {
    if (!g_nvn_vk.device || !c) return;

    if (!c->cmd) {
        VkCommandBufferAllocateInfo alloc_info = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = g_nvn_vk.cmd_pool,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };
        if (vkAllocateCommandBuffers(g_nvn_vk.device, &alloc_info, &c->cmd) != VK_SUCCESS) {
            LOG_E("NVN_VK", "Failed to allocate command buffer");
            return;
        }
    }

    vkResetCommandBuffer(c->cmd, 0);

    VkCommandBufferBeginInfo begin_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    vkBeginCommandBuffer(c->cmd, &begin_info);
    c->recording = 1;
    c->bound_rt = NULL;
}

void nvn_vk_cmd_set_render_targets(NvnVkCmdBuf *c, NvnVkTexture *rt) {
    if (!c || !c->recording || !rt || !rt->image) return;

    if (c->bound_rt) {
        vkCmdEndRendering(c->cmd);
        c->bound_rt = NULL;
    }

    /* Transition attachment image layout to COLOR_ATTACHMENT_OPTIMAL */
    if (rt->current_layout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
        VkImageMemoryBarrier barrier = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .oldLayout = rt->current_layout,
            .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = rt->image,
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
            .srcAccessMask = 0,
            .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT,
        };
        vkCmdPipelineBarrier(c->cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             0, 0, NULL, 0, NULL, 1, &barrier);
        rt->current_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }

    /* Vulkan 1.3 Dynamic Rendering */
    VkRenderingAttachmentInfo color_attach = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = rt->view,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };

    VkRenderingInfo rendering_info = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {
            .offset = { 0, 0 },
            .extent = { (uint32_t)rt->width, (uint32_t)rt->height },
        },
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color_attach,
    };

    vkCmdBeginRendering(c->cmd, &rendering_info);
    c->bound_rt = rt;

    /* Set default viewport & scissor matching the target size */
    VkViewport vp = {
        .x = 0.0f,
        .y = 0.0f,
        .width = (float)rt->width,
        .height = (float)rt->height,
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    vkCmdSetViewport(c->cmd, 0, 1, &vp);

    VkRect2D sc = {
        .offset = { 0, 0 },
        .extent = { (uint32_t)rt->width, (uint32_t)rt->height },
    };
    vkCmdSetScissor(c->cmd, 0, 1, &sc);
}

void nvn_vk_cmd_clear_color(NvnVkCmdBuf *c, float r, float g, float b, float a) {
    if (!c || !c->recording || !c->bound_rt) return;

    VkClearAttachment clear_attach = {
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .colorAttachment = 0,
        .clearValue = { .color = { .float32 = { r, g, b, a } } },
    };

    VkClearRect clear_rect = {
        .rect = {
            .offset = { 0, 0 },
            .extent = { (uint32_t)c->bound_rt->width, (uint32_t)c->bound_rt->height },
        },
        .baseArrayLayer = 0,
        .layerCount = 1,
    };

    vkCmdClearAttachments(c->cmd, 1, &clear_attach, 1, &clear_rect);
}

void nvn_vk_cmd_end(NvnVkCmdBuf *c) {
    if (!c || !c->recording) return;

    if (c->bound_rt) {
        vkCmdEndRendering(c->cmd);
        c->bound_rt = NULL;
    }

    vkEndCommandBuffer(c->cmd);
    c->recording = 0;
}

void nvn_vk_cmd_submit(NvnVkCmdBuf *c) {
    if (!g_nvn_vk.graphics_queue || !c || !c->cmd) return;

    if (c->recording) {
        nvn_vk_cmd_end(c);
    }

    VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &c->cmd,
    };

    vkQueueSubmit(g_nvn_vk.graphics_queue, 1, &submit, VK_NULL_HANDLE);
}
