/*
 * CerezaPC cvk — post-processing at present (graphics.ini scaling_filter, antialiasing, sharpness; read at every
 * present, so the PC settings panel applies them at once).
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * The chain, on the game's window texture (its image, already at the internal resolution):
 *   1. anti-aliasing at that resolution: FXAA (one pass) or SMAA 1x (edges -> blending weights -> blend), into `aa`;
 *   2. scaling into the window's picture rectangle (aspect = keep: black bars around it): scale.frag with the chosen
 *      filter, or FSR 1: EASU into `easu` (the rectangle's size), then RCAS (sharpness) into the window.
 * Plain bilinear without anti-aliasing stays on the old path (a blit, cvk_scale.c).
 * Every image here is RGBA8 / RG8 UNORM: the game's picture is already gamma-encoded and the swapchain is UNORM.
 */
#include <string.h>

#include "cvk_post.h"
#include "gfx_options.h"

typedef struct { VkImage img; VkDeviceMemory mem; VkImageView view; VkFormat fmt; uint32_t w, h; VkImageLayout layout; } PImg;

static struct {
    int ready, failed;
    VkSampler linear, nearest;
    VkDescriptorSetLayout dsl[4];   /* by sampled images: 1, 2, 3 */
    VkPipelineLayout pl[4];
    VkDescriptorPool pool;
    PImg aa, edges, weights, easu, area, search;
} g;
static long g_frames[CVK_P_COUNT];

int cvk_post_wanted(void) {
    const GfxOptions *o = gfx_options();
    return o->scale_filter != GFX_FILTER_BILINEAR || o->antialiasing != 0;
}

/* ---- images */
static void img_free(PImg *p) {
    if (p->view) vkDestroyImageView(g_cvk.dev, p->view, NULL);
    if (p->img) vkDestroyImage(g_cvk.dev, p->img, NULL);
    if (p->mem) vkFreeMemory(g_cvk.dev, p->mem, NULL);
    memset(p, 0, sizeof *p);
}

static int img_make(PImg *p, VkFormat fmt, uint32_t w, uint32_t h, VkImageUsageFlags usage) {
    if (p->img && p->fmt == fmt && p->w == w && p->h == h) return 1;
    if (p->img) {
        vkQueueWaitIdle(g_cvk.queue);                    /* the old one may be in the last present */
        img_free(p);
    }
    VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmt,
                            .extent = {w, h, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                            .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage | VK_IMAGE_USAGE_SAMPLED_BIT};
    if (vkCreateImage(g_cvk.dev, &ci, NULL, &p->img) != VK_SUCCESS) return 0;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(g_cvk.dev, p->img, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size,
                               .memoryTypeIndex = cvk_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
    if (vkAllocateMemory(g_cvk.dev, &ai, NULL, &p->mem) != VK_SUCCESS) return 0;
    vkBindImageMemory(g_cvk.dev, p->img, p->mem, 0);
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = p->img,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmt,
                                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    if (vkCreateImageView(g_cvk.dev, &vi, NULL, &p->view) != VK_SUCCESS) return 0;
    p->fmt = fmt;
    p->w = w;
    p->h = h;
    p->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return 1;
}

static void barrier(VkCommandBuffer cmd, VkImage img, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                              .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .oldLayout = from,
                              .newLayout = to, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = img,
                              .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &b);
}

static void img_to(VkCommandBuffer cmd, PImg *p, VkImageLayout to) {
    if (p->layout == to) return;
    barrier(cmd, p->img, p->layout, to);
    p->layout = to;
}

/* the SMAA tables, once: through a host-visible buffer (one-off submit; the caller holds g_cvk.lock) */
static int upload(PImg *p, VkFormat fmt, uint32_t w, uint32_t h, const uint8_t *data, size_t bytes) {
    if (!img_make(p, fmt, w, h, VK_IMAGE_USAGE_TRANSFER_DST_BIT)) return 0;
    CvkSpan sp;
    void *dst = cvk_buf_alloc(bytes, &sp);               /* the ring: free again after this one-off wait */
    if (!dst) return 0;
    memcpy(dst, data, bytes);
    VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_cvk.pool,
                                      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    VkCommandBuffer cmd;
    if (vkAllocateCommandBuffers(g_cvk.dev, &ai, &cmd) != VK_SUCCESS) return 0;
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(cmd, &bi);
    img_to(cmd, p, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy r = {.bufferOffset = sp.off, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                           .imageExtent = {w, h, 1}};
    vkCmdCopyBufferToImage(cmd, sp.buf, p->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    img_to(cmd, p, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
    vkQueueSubmit(g_cvk.queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(g_cvk.queue);
    vkFreeCommandBuffers(g_cvk.dev, g_cvk.pool, 1, &cmd);
    cvk_buf_reset();
    return 1;
}

static int init(void) {
    if (g.ready || g.failed) return g.ready;
    g.failed = 1;
    VkSamplerCreateInfo sc = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR,
                              .minFilter = VK_FILTER_LINEAR, .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 0.25f};
    if (vkCreateSampler(g_cvk.dev, &sc, NULL, &g.linear) != VK_SUCCESS) return 0;
    sc.magFilter = sc.minFilter = VK_FILTER_NEAREST;
    if (vkCreateSampler(g_cvk.dev, &sc, NULL, &g.nearest) != VK_SUCCESS) return 0;
    VkPushConstantRange pc = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(CvkPostPC)};
    for (int n = 1; n <= 3; n++) {
        VkDescriptorSetLayoutBinding b[3];
        for (int i = 0; i < n; i++) {
            b[i] = (VkDescriptorSetLayoutBinding){(uint32_t)i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                                  VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
        }
        VkDescriptorSetLayoutCreateInfo dl = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                              .bindingCount = (uint32_t)n, .pBindings = b};
        if (vkCreateDescriptorSetLayout(g_cvk.dev, &dl, NULL, &g.dsl[n]) != VK_SUCCESS) return 0;
        VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
                                         .pSetLayouts = &g.dsl[n], .pushConstantRangeCount = 1, .pPushConstantRanges = &pc};
        if (vkCreatePipelineLayout(g_cvk.dev, &pl, NULL, &g.pl[n]) != VK_SUCCESS) return 0;
    }
    VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64};
    VkDescriptorPoolCreateInfo dp = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 16,
                                     .poolSizeCount = 1, .pPoolSizes = &ps};
    if (vkCreateDescriptorPool(g_cvk.dev, &dp, NULL, &g.pool) != VK_SUCCESS) return 0;
    if (!upload(&g.area, VK_FORMAT_R8G8_UNORM, 160, 560, cvk_smaa_area, 160 * 560 * 2)) return 0;
    if (!upload(&g.search, VK_FORMAT_R8_UNORM, 64, 16, cvk_smaa_search, 64 * 16)) return 0;
    g.failed = 0;
    g.ready = 1;
    LOG_I("CVK", "post-processing ready (filters, FXAA, SMAA 1x, FSR 1)");
    return 1;
}

/* ---- one pass: the program over `area` of the target (cleared to black first when `clear`) */
typedef struct { VkImageView view; VkSampler smp; } Src;

static void pass(VkCommandBuffer cmd, int prog, VkImageView target, VkFormat fmt, VkExtent2D ext, VkRect2D area, int clear,
                 const Src *src, const CvkPostPC *pc) {
    int n = cvk_post_nsrc(prog);
    VkPipeline pipe = cvk_post_pipeline(prog, fmt, g.pl[n]);
    VkDescriptorSet set;
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = g.pool,
                                      .descriptorSetCount = 1, .pSetLayouts = &g.dsl[n]};
    if (!pipe || vkAllocateDescriptorSets(g_cvk.dev, &ai, &set) != VK_SUCCESS) return;
    VkDescriptorImageInfo ii[3];
    VkWriteDescriptorSet w[3];
    for (int i = 0; i < n; i++) {
        ii[i] = (VkDescriptorImageInfo){src[i].smp, src[i].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        w[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = (uint32_t)i,
                                      .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                      .pImageInfo = &ii[i]};
    }
    vkUpdateDescriptorSets(g_cvk.dev, (uint32_t)n, w, 0, NULL);
    VkRenderingAttachmentInfo at = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = target,
                                    .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                    .loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {{0, 0}, ext}, .layerCount = 1,
                          .colorAttachmentCount = 1, .pColorAttachments = &at};
    vkCmdBeginRendering(cmd, &ri);
    VkViewport vp = {(float)area.offset.x, (float)area.offset.y, (float)area.extent.width, (float)area.extent.height, 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &area);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.pl[n], 0, 1, &set, 0, NULL);
    vkCmdPushConstants(cmd, g.pl[n], VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof *pc, pc);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    g_frames[prog]++;
}

static CvkPostPC scale_pc(uint32_t sw, uint32_t sh, uint32_t dw, uint32_t dh, int mode) {
    CvkPostPC pc;
    memset(&pc, 0, sizeof pc);
    pc.s.src_size[0] = (float)sw;
    pc.s.src_size[1] = (float)sh;
    pc.s.dst_size[0] = (float)dw;
    pc.s.dst_size[1] = (float)dh;
    pc.s.mode = mode;
    return pc;
}

/* ---- anti-aliasing at the game's resolution: the source view in, `aa` out (or the source when off / failed) */
static VkImageView antialias(VkCommandBuffer cmd, VkImageView src, uint32_t w, uint32_t h, int aa) {
    VkImageUsageFlags rt = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VkExtent2D ext = {w, h};
    VkRect2D all = {{0, 0}, ext};
    CvkPostPC pc = scale_pc(w, h, w, h, 0);
    if (!aa || !img_make(&g.aa, VK_FORMAT_R8G8B8A8_UNORM, w, h, rt)) return src;
    if (aa == 2) {
        if (!img_make(&g.edges, VK_FORMAT_R8G8_UNORM, w, h, rt) || !img_make(&g.weights, VK_FORMAT_R8G8B8A8_UNORM, w, h, rt))
            return src;
        Src s1[1] = {{src, g.linear}};
        img_to(cmd, &g.edges, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        pass(cmd, CVK_P_SMAA_EDGE, g.edges.view, g.edges.fmt, ext, all, 1, s1, &pc);
        img_to(cmd, &g.edges, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        Src s2[3] = {{g.edges.view, g.linear}, {g.area.view, g.linear}, {g.search.view, g.nearest}};
        img_to(cmd, &g.weights, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        pass(cmd, CVK_P_SMAA_WEIGHT, g.weights.view, g.weights.fmt, ext, all, 1, s2, &pc);
        img_to(cmd, &g.weights, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        Src s3[2] = {{src, g.linear}, {g.weights.view, g.linear}};
        img_to(cmd, &g.aa, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        pass(cmd, CVK_P_SMAA_BLEND, g.aa.view, g.aa.fmt, ext, all, 0, s3, &pc);
    } else {
        Src s1[1] = {{src, g.linear}};
        img_to(cmd, &g.aa, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        pass(cmd, CVK_P_FXAA, g.aa.view, g.aa.fmt, ext, all, 0, s1, &pc);
    }
    img_to(cmd, &g.aa, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return g.aa.view;
}

/* Called by the present (cvk_swap.c) with g_cvk.lock held; the swapchain image is in UNDEFINED layout and leaves in
 * PRESENT_SRC. */
void cvk_post_present(VkCommandBuffer cmd, CvkTex *t, uint32_t sc_index) {
    const GfxOptions *o = gfx_options();
    VkImage dst = g_cvk.sc_images[sc_index];
    VkImageView dview = g_cvk.sc_views[sc_index];
    VkExtent2D de = g_cvk.sc_extent, se = {(uint32_t)t->iw, (uint32_t)t->ih};
    VkRect2D rect = cvk_scale_rect(se, de);
    barrier(cmd, dst, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    if (init()) {
        vkResetDescriptorPool(g_cvk.dev, g.pool, 0);
        cvk_tex_layout(cmd, t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        VkImageView src = antialias(cmd, t->view, se.width, se.height, o->antialiasing);
        if (o->scale_filter == GFX_FILTER_FSR1 &&
            img_make(&g.easu, VK_FORMAT_R8G8B8A8_UNORM, rect.extent.width, rect.extent.height, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
            CvkPostPC pc;
            memset(&pc, 0, sizeof pc);
            cvk_fsr_easu_con(pc.f.con, (float)se.width, (float)se.height, (float)rect.extent.width, (float)rect.extent.height);
            Src s[1] = {{src, g.linear}};
            VkExtent2D ee = rect.extent;
            img_to(cmd, &g.easu, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            pass(cmd, CVK_P_EASU, g.easu.view, g.easu.fmt, ee, (VkRect2D){{0, 0}, ee}, 0, s, &pc);
            img_to(cmd, &g.easu, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            cvk_fsr_rcas_con(pc.f.con, o->sharpness);
            pc.f.origin[0] = (float)rect.offset.x;
            pc.f.origin[1] = (float)rect.offset.y;
            Src r[1] = {{g.easu.view, g.nearest}};
            pass(cmd, CVK_P_RCAS, dview, g_cvk.sc_format, de, rect, 1, r, &pc);
        } else {
            int mode = o->scale_filter == GFX_FILTER_FSR1 ? GFX_FILTER_BILINEAR : o->scale_filter;   /* GFX_FILTER_* = mode */
            CvkPostPC pc = scale_pc(se.width, se.height, rect.extent.width, rect.extent.height, mode);
            Src s[1] = {{src, g.linear}};
            pass(cmd, CVK_P_SCALE, dview, g_cvk.sc_format, de, rect, 1, s, &pc);
        }
    }
    barrier(cmd, dst, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
}

void cvk_post_report(FILE *out) {
    const GfxOptions *o = gfx_options();
    fprintf(out, "cvk: post-processing: filter %s, antialiasing %s; passes: scale %ld, fxaa %ld, smaa %ld, fsr %ld\n",
            gfx_filter_name(o->scale_filter), o->antialiasing == 2 ? "smaa" : o->antialiasing ? "fxaa" : "off",
            g_frames[CVK_P_SCALE], g_frames[CVK_P_FXAA], g_frames[CVK_P_SMAA_BLEND], g_frames[CVK_P_RCAS]);
}
