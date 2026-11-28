/*
 * CerezaPC cvk — FSR Frame Generation (Depth + Camera Motion Vectors + Hierarchical Optical Flow + Interpolation).
 * Linux First: POSIX / C11, pure Vulkan compute pipeline (no Windows DLLs). Budget: <= 450 lines.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cvk_fg.h"
#include "gfx_options.h"
#include "pcmenu_vk.h"

int cvk_prep_active(void);

typedef struct {
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    VkFormat fmt;
    VkImageAspectFlags aspect;
    uint32_t w, h;
    VkImageLayout layout;
} FgImg;

static struct {
    int ready, failed;
    VkSampler linear, nearest;
    VkDescriptorSetLayout dsl[CVK_FG_COUNT];
    VkPipelineLayout pl[CVK_FG_COUNT];
    VkDescriptorPool pool;
    VkCommandBuffer cmd;
    VkFence fence;
    VkBuffer ubo_buf;
    VkDeviceMemory ubo_mem;
    void *ubo_map;
    FgImg prev, curr_rgb, depth_copy, mv_cam, flow_coarse, flow_fine, interp;
    VkImage depth_view_img;
    VkImageView depth_view;
    CvkTex out_tex;
    int has_prev;
    long frames_gen, frames_cut, cam_hits;
    double last_ms, ema_dt_ms;
} g;

static struct {
    CvkTex *depth;
    float vp_curr[16], vp_prev[16];
    float cam_pos[3], prev_pos[3];
    int has_cam, has_prev_cam, depth_copied, draws;
} g_cam;

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec * 1e-6;
}

int cvk_fg_active(void) {
    return gfx_options()->frame_gen != 0 && pcmenu_kind() == 0 && !cvk_prep_active();
}

static void img_free(FgImg *p) {
    if (p->view) vkDestroyImageView(g_cvk.dev, p->view, NULL);
    if (p->img) vkDestroyImage(g_cvk.dev, p->img, NULL);
    if (p->mem) vkFreeMemory(g_cvk.dev, p->mem, NULL);
    memset(p, 0, sizeof *p);
}

static int img_make(FgImg *p, VkFormat fmt, VkImageAspectFlags aspect, uint32_t w, uint32_t h, VkImageUsageFlags usage) {
    if (p->img && p->fmt == fmt && p->w == w && p->h == h) return 1;
    if (p->img) {
        vkQueueWaitIdle(g_cvk.queue);
        img_free(p);
    }
    VkImageCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmt,
        .extent = {w, h, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage | VK_IMAGE_USAGE_SAMPLED_BIT,
    };
    if (vkCreateImage(g_cvk.dev, &ci, NULL, &p->img) != VK_SUCCESS) return 0;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(g_cvk.dev, p->img, &req);
    VkMemoryAllocateInfo ai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size,
        .memoryTypeIndex = cvk_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    if (vkAllocateMemory(g_cvk.dev, &ai, NULL, &p->mem) != VK_SUCCESS) return 0;
    vkBindImageMemory(g_cvk.dev, p->img, p->mem, 0);
    VkImageViewCreateInfo vi = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = p->img,
        .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmt,
        .subresourceRange = {aspect, 0, 1, 0, 1},
    };
    if (vkCreateImageView(g_cvk.dev, &vi, NULL, &p->view) != VK_SUCCESS) return 0;
    p->fmt = fmt;
    p->aspect = aspect;
    p->w = w;
    p->h = h;
    p->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return 1;
}

static void barrier_aspect(VkCommandBuffer cmd, VkImage img, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        .oldLayout = from, .newLayout = to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = img, .subresourceRange = {aspect, 0, 1, 0, 1},
    };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &b);
}

static void img_to(VkCommandBuffer cmd, FgImg *p, VkImageLayout to) {
    if (p->layout == to) return;
    barrier_aspect(cmd, p->img, VK_IMAGE_ASPECT_COLOR_BIT, p->layout, to);
    p->layout = to;
}

static int make_layout(int prog, const VkDescriptorSetLayoutBinding *b, int n, uint32_t pc_bytes) {
    VkDescriptorSetLayoutCreateInfo dl = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = (uint32_t)n, .pBindings = b,
    };
    if (vkCreateDescriptorSetLayout(g_cvk.dev, &dl, NULL, &g.dsl[prog]) != VK_SUCCESS) return 0;
    VkPushConstantRange pcr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, pc_bytes};
    VkPipelineLayoutCreateInfo pl = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &g.dsl[prog],
        .pushConstantRangeCount = pc_bytes ? 1u : 0u, .pPushConstantRanges = pc_bytes ? &pcr : NULL,
    };
    return vkCreatePipelineLayout(g_cvk.dev, &pl, NULL, &g.pl[prog]) == VK_SUCCESS;
}

static int init_fg(void) {
    if (g.ready || g.failed) return g.ready;
    g.failed = 1;
    VkSamplerCreateInfo sc = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 0.25f,
    };
    if (vkCreateSampler(g_cvk.dev, &sc, NULL, &g.linear) != VK_SUCCESS) return 0;
    sc.magFilter = sc.minFilter = VK_FILTER_NEAREST;
    if (vkCreateSampler(g_cvk.dev, &sc, NULL, &g.nearest) != VK_SUCCESS) return 0;

    VkDescriptorSetLayoutBinding b_mv[3] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    VkDescriptorSetLayoutBinding b_c[4] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    VkDescriptorSetLayoutBinding b_f[5] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    if (!make_layout(CVK_FG_MV, b_mv, 3, 0) || !make_layout(CVK_FG_COARSE, b_c, 4, sizeof(CvkFgFlowPC)) ||
        !make_layout(CVK_FG_FINE, b_f, 5, sizeof(CvkFgFlowPC)) || !make_layout(CVK_FG_INTERP, b_c, 4, sizeof(CvkFgInterpPC)))
        return 0;

    VkDescriptorPoolSize ps[3] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 16},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 8},
    };
    VkDescriptorPoolCreateInfo dp = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 16, .poolSizeCount = 3, .pPoolSizes = ps,
    };
    if (vkCreateDescriptorPool(g_cvk.dev, &dp, NULL, &g.pool) != VK_SUCCESS) return 0;

    VkCommandBufferAllocateInfo cai = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_cvk.pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1,
    };
    VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
    if (vkAllocateCommandBuffers(g_cvk.dev, &cai, &g.cmd) != VK_SUCCESS ||
        vkCreateFence(g_cvk.dev, &fi, NULL, &g.fence) != VK_SUCCESS)
        return 0;

    VkBufferCreateInfo bi = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = sizeof(CvkFgCamUBO),
        .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
    };
    if (vkCreateBuffer(g_cvk.dev, &bi, NULL, &g.ubo_buf) != VK_SUCCESS) return 0;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(g_cvk.dev, g.ubo_buf, &req);
    VkMemoryAllocateInfo ai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size,
        .memoryTypeIndex = cvk_memory_type(req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
    };
    if (vkAllocateMemory(g_cvk.dev, &ai, NULL, &g.ubo_mem) != VK_SUCCESS) return 0;
    vkBindBufferMemory(g_cvk.dev, g.ubo_buf, g.ubo_mem, 0);
    if (vkMapMemory(g_cvk.dev, g.ubo_mem, 0, sizeof(CvkFgCamUBO), 0, &g.ubo_map) != VK_SUCCESS) return 0;

    g.failed = 0;
    g.ready = 1;
    LOG_I("CVK", "FSR frame generation ready (depth + camera MV + hierarchical optical flow)");
    return 1;
}

void cvk_fg_track_camera(CvkTex *depth, const float ubo0[64]) {
    if (!depth || !ubo0 || cvk_swap_fg_state() != CVK_FGS_ON) return;
    if (depth->samples > 1 || depth->width < 640 || depth->width == depth->height) return;
    if (fabsf(ubo0[31]) > 0.01f || fabsf(ubo0[30] + 1.0f) > 0.05f) return;
    g_cam.depth = depth;
    memcpy(g_cam.vp_curr, ubo0 + 32, sizeof g_cam.vp_curr);
    g_cam.cam_pos[0] = ubo0[51];
    g_cam.cam_pos[1] = ubo0[55];
    g_cam.cam_pos[2] = ubo0[59];
    g_cam.has_cam = 1;
    g_cam.draws++;
}

int cvk_fg_needs_depth_copy(const CvkTex *depth) {
    return depth && cvk_swap_fg_state() == CVK_FGS_ON && g_cam.has_cam && depth == g_cam.depth && g_cam.draws >= 10 && !g_cam.depth_copied;
}

void cvk_fg_copy_depth(VkCommandBuffer cmd, CvkTex *depth) {
    if (!depth || !cvk_tex_image(depth) || !init_fg()) return;
    uint32_t w = (uint32_t)depth->iw, h = (uint32_t)depth->ih;
    if (!img_make(&g.depth_copy, depth->vkformat, depth->aspect, w, h, VK_IMAGE_USAGE_TRANSFER_DST_BIT)) return;
    if (g.depth_view_img != g.depth_copy.img) {
        if (g.depth_view) vkDestroyImageView(g_cvk.dev, g.depth_view, NULL);
        g.depth_view = VK_NULL_HANDLE;
        VkImageViewCreateInfo vi = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = g.depth_copy.img,
            .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = depth->vkformat,
            .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1},
        };
        if (vkCreateImageView(g_cvk.dev, &vi, NULL, &g.depth_view) != VK_SUCCESS) return;
        g.depth_view_img = g.depth_copy.img;
    }

    VkImageLayout old_d = depth->layout;
    cvk_tex_layout(cmd, depth, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    barrier_aspect(cmd, g.depth_copy.img, depth->aspect, g.depth_copy.layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageCopy region = {
        .srcSubresource = {depth->aspect, 0, 0, 1},
        .dstSubresource = {depth->aspect, 0, 0, 1},
        .extent = {w, h, 1},
    };
    vkCmdCopyImage(cmd, depth->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   g.depth_copy.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    barrier_aspect(cmd, g.depth_copy.img, depth->aspect,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    g.depth_copy.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    cvk_tex_layout(cmd, depth, old_d != VK_IMAGE_LAYOUT_UNDEFINED ? old_d : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    g_cam.depth_copied = 1;
}

static void copy_tex_to_img(VkCommandBuffer cmd, CvkTex *src, FgImg *dst) {
    uint32_t w = (uint32_t)src->iw, h = (uint32_t)src->ih;
    cvk_tex_layout(cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    img_to(cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (src->vkformat == dst->fmt) {
        VkImageCopy r = {
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .extent = {w, h, 1},
        };
        vkCmdCopyImage(cmd, src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       dst->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    } else {
        VkImageBlit b = {
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .srcOffsets = {{0, 0, 0}, {(int32_t)w, (int32_t)h, 1}},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstOffsets = {{0, 0, 0}, {(int32_t)w, (int32_t)h, 1}},
        };
        vkCmdBlitImage(cmd, src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       dst->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_NEAREST);
    }
    img_to(cmd, dst, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

static VkDescriptorSet alloc_set(int prog) {
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkDescriptorSetAllocateInfo ai = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = g.pool, .descriptorSetCount = 1, .pSetLayouts = &g.dsl[prog],
    };
    if (vkAllocateDescriptorSets(g_cvk.dev, &ai, &set) != VK_SUCCESS) return VK_NULL_HANDLE;
    return set;
}

static void bind_dispatch(VkCommandBuffer cmd, int prog, VkDescriptorSet set, const void *pc, uint32_t pc_sz,
                          uint32_t gx, uint32_t gy) {
    VkPipeline pipe = cvk_fg_pipeline(prog, g.pl[prog]);
    if (!pipe || !set) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.pl[prog], 0, 1, &set, 0, NULL);
    if (pc && pc_sz) vkCmdPushConstants(cmd, g.pl[prog], VK_SHADER_STAGE_COMPUTE_BIT, 0, pc_sz, pc);
    vkCmdDispatch(cmd, gx, gy, 1);
}

static void write_img(VkDescriptorSet set, uint32_t binding, VkDescriptorType type, VkImageView view,
                      VkSampler smp, VkImageLayout layout) {
    VkDescriptorImageInfo ii = {smp, view, layout};
    VkWriteDescriptorSet w = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = binding,
        .descriptorCount = 1, .descriptorType = type, .pImageInfo = &ii,
    };
    vkUpdateDescriptorSets(g_cvk.dev, 1, &w, 0, NULL);
}

static int ensure_targets(uint32_t w, uint32_t h) {
    uint32_t cw = (w + 3u) / 4u, ch = (h + 3u) / 4u;
    VkImageUsageFlags cs = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImageUsageFlags cp = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    int prev_ok = g.prev.img && g.prev.w == w && g.prev.h == h;
    if (!img_make(&g.prev, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, w, h, cp) ||
        !img_make(&g.curr_rgb, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, w, h, cp) ||
        !img_make(&g.mv_cam, VK_FORMAT_R16G16_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, w, h, cs) ||
        !img_make(&g.flow_coarse, VK_FORMAT_R16G16_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, cw, ch, cs) ||
        !img_make(&g.flow_fine, VK_FORMAT_R16G16_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, w, h, cs) ||
        !img_make(&g.interp, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, w, h,
                  VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT))
        return 0;
    if (!prev_ok) g.has_prev = 0;
    memset(&g.out_tex, 0, sizeof g.out_tex);
    g.out_tex.image = g.interp.img;
    g.out_tex.view = g.interp.view;
    g.out_tex.iw = g.out_tex.width = (int)w;
    g.out_tex.ih = g.out_tex.height = (int)h;
    g.out_tex.vkformat = VK_FORMAT_R8G8B8A8_UNORM;
    g.out_tex.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    g.out_tex.levels = g.out_tex.depth = g.out_tex.samples = g.out_tex.target = 1;
    g.out_tex.scale = 1.0f;
    return 1;
}

static int camera_cut(void) {
    if (!g_cam.has_cam || !g_cam.has_prev_cam) return 1;
    float dx = g_cam.cam_pos[0] - g_cam.prev_pos[0];
    float dy = g_cam.cam_pos[1] - g_cam.prev_pos[1];
    float dz = g_cam.cam_pos[2] - g_cam.prev_pos[2];
    return dx * dx + dy * dy + dz * dz > 100.0f;
}

int cvk_fg_step(CvkTex *curr, CvkTex **out_interp) {
    *out_interp = NULL;
    if (!curr || !cvk_fg_active() || !init_fg()) {
        g.has_prev = 0;
        g_cam.has_cam = g_cam.has_prev_cam = g_cam.depth_copied = g_cam.draws = 0;
        return 0;
    }
    double t_now = now_ms();
    if (g.last_ms > 0.0) {
        double dt = t_now - g.last_ms;
        if (dt >= 4.0 && dt <= 50.0) g.ema_dt_ms = g.ema_dt_ms > 0.0 ? g.ema_dt_ms * 0.8 + dt * 0.2 : dt;
    }
    g.last_ms = t_now;

    uint32_t w = (uint32_t)curr->iw, h = (uint32_t)curr->ih;
    uint32_t cw = (w + 3u) / 4u, ch = (h + 3u) / 4u;
    if (!w || !h) return 0;
    vkWaitForFences(g_cvk.dev, 1, &g.fence, VK_TRUE, UINT64_MAX);
    if (!ensure_targets(w, h)) return 0;
    vkResetFences(g_cvk.dev, 1, &g.fence);
    vkResetCommandBuffer(g.cmd, 0);
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(g.cmd, &bi);

    copy_tex_to_img(g.cmd, curr, &g.curr_rgb);
    if (g_cam.has_cam && !g_cam.depth_copied && g_cam.depth) cvk_fg_copy_depth(g.cmd, g_cam.depth);

    int cut = g_cam.has_cam && g_cam.has_prev_cam && camera_cut();
    int use_cam_mv = 0;
    if (g.has_prev && !cut && g_cam.has_cam && g_cam.has_prev_cam && g.depth_view &&
        g.depth_copy.w == w && g.depth_copy.h == h) {
        float inv_rm[16];
        if (cvk_fg_invert4x4(g_cam.vp_curr, inv_rm)) {
            CvkFgCamUBO ubo;
            cvk_fg_transpose4x4(inv_rm, ubo.inv_vp_curr);
            cvk_fg_transpose4x4(g_cam.vp_prev, ubo.vp_prev);
            ubo.size[0] = (int32_t)w;
            ubo.size[1] = (int32_t)h;
            ubo.max_mv = 96.0f;
            ubo.pad = 0;
            memcpy(g.ubo_map, &ubo, sizeof ubo);
            use_cam_mv = 1;
            g.cam_hits++;
        }
    }

    int ready_out = 0;
    if (g.has_prev && !cut) {
        vkResetDescriptorPool(g_cvk.dev, g.pool, 0);
        if (use_cam_mv) {
            VkDescriptorSet s_mv = alloc_set(CVK_FG_MV);
            img_to(g.cmd, &g.mv_cam, VK_IMAGE_LAYOUT_GENERAL);
            write_img(s_mv, 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, g.depth_view, g.nearest,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            write_img(s_mv, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, g.mv_cam.view, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_GENERAL);
            VkDescriptorBufferInfo dbi = {g.ubo_buf, 0, sizeof(CvkFgCamUBO)};
            VkWriteDescriptorSet wu = {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = s_mv, .dstBinding = 2,
                .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &dbi,
            };
            vkUpdateDescriptorSets(g_cvk.dev, 1, &wu, 0, NULL);
            bind_dispatch(g.cmd, CVK_FG_MV, s_mv, NULL, 0, (w + 7u) / 8u, (h + 7u) / 8u);
            img_to(g.cmd, &g.mv_cam, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        } else {
            img_to(g.cmd, &g.mv_cam, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }

        CvkFgFlowPC fpc = {{(int32_t)w, (int32_t)h}, {(int32_t)cw, (int32_t)ch}, use_cam_mv, 0};
        VkDescriptorSet s_c = alloc_set(CVK_FG_COARSE);
        img_to(g.cmd, &g.flow_coarse, VK_IMAGE_LAYOUT_GENERAL);
        write_img(s_c, 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, g.prev.view, g.linear, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        write_img(s_c, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, g.curr_rgb.view, g.linear, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        write_img(s_c, 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, g.mv_cam.view, g.linear, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        write_img(s_c, 3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, g.flow_coarse.view, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_GENERAL);
        bind_dispatch(g.cmd, CVK_FG_COARSE, s_c, &fpc, sizeof fpc, (cw + 7u) / 8u, (ch + 7u) / 8u);
        img_to(g.cmd, &g.flow_coarse, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

        VkDescriptorSet s_f = alloc_set(CVK_FG_FINE);
        img_to(g.cmd, &g.flow_fine, VK_IMAGE_LAYOUT_GENERAL);
        write_img(s_f, 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, g.prev.view, g.linear, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        write_img(s_f, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, g.curr_rgb.view, g.linear, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        write_img(s_f, 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, g.mv_cam.view, g.linear, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        write_img(s_f, 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, g.flow_coarse.view, g.linear, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        write_img(s_f, 4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, g.flow_fine.view, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_GENERAL);
        bind_dispatch(g.cmd, CVK_FG_FINE, s_f, &fpc, sizeof fpc, (w + 7u) / 8u, (h + 7u) / 8u);
        img_to(g.cmd, &g.flow_fine, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

        CvkFgInterpPC ipc = {{(int32_t)w, (int32_t)h}, 0.5f, 0};
        VkDescriptorSet s_i = alloc_set(CVK_FG_INTERP);
        img_to(g.cmd, &g.interp, VK_IMAGE_LAYOUT_GENERAL);
        write_img(s_i, 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, g.prev.view, g.linear, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        write_img(s_i, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, g.curr_rgb.view, g.linear, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        write_img(s_i, 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, g.flow_fine.view, g.nearest, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        write_img(s_i, 3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, g.interp.view, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_GENERAL);
        bind_dispatch(g.cmd, CVK_FG_INTERP, s_i, &ipc, sizeof ipc, (w + 7u) / 8u, (h + 7u) / 8u);
        img_to(g.cmd, &g.interp, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        g.out_tex.layout = g.interp.layout;
        ready_out = 1;
        g.frames_gen++;
    } else if (cut) {
        g.frames_cut++;
    }

    copy_tex_to_img(g.cmd, curr, &g.prev);
    vkEndCommandBuffer(g.cmd);
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &g.cmd};
    if (vkQueueSubmit(g_cvk.queue, 1, &si, g.fence) != VK_SUCCESS) {
        vkQueueWaitIdle(g_cvk.queue);
        vkDestroyFence(g_cvk.dev, g.fence, NULL);
        VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
        vkCreateFence(g_cvk.dev, &fi, NULL, &g.fence);
        ready_out = 0;
    }

    g.has_prev = 1;
    if (g_cam.has_cam) {
        memcpy(g_cam.vp_prev, g_cam.vp_curr, sizeof g_cam.vp_prev);
        memcpy(g_cam.prev_pos, g_cam.cam_pos, sizeof g_cam.prev_pos);
        g_cam.has_prev_cam = 1;
    } else {
        g_cam.has_prev_cam = 0;
    }
    g_cam.has_cam = g_cam.depth_copied = g_cam.draws = 0;
    if (ready_out) *out_interp = &g.out_tex;
    return ready_out;
}

double cvk_fg_half_wait_ms(void) {
    double dt = g.ema_dt_ms > 0.0 ? g.ema_dt_ms : 16.6667;
    double half = 0.5 * dt - 1.0;
    return half > 1.0 ? half : 0.0;
}

void cvk_fg_report(FILE *out) {
    if (!gfx_options()->frame_gen && !g.frames_gen) return;
    fprintf(out, "cvk: frame generation (FSR): %ld interpolated frames, %ld camera-MV frames, %ld scene-cut resets\n",
            g.frames_gen, g.cam_hits, g.frames_cut);
}
