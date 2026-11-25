/*
 * CerezaPC cvk — replay of recorded NVN command buffers into one Vulkan command buffer per submit.
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * Milestone M1: render targets (dynamic rendering, begun lazily at the first operation that needs the pass) and clears.
 * M2: a target takes the guest texels before its pass loads it (cvk_tex_sync) and counts as drawn after.
 * The submit waits for the GPU (shortcut: synchronous execution; a fence ring replaces it when draws are measured).
 */
#include <string.h>

#include "cvk_ops.h"

typedef struct {
    CvkRtsBlob rt;                  /* bound targets */
    int have_rt, in_pass;
    VkRect2D area;
} ExecState;

static void end_pass(VkCommandBuffer cmd, ExecState *s) {
    if (!s->in_pass) return;
    vkCmdEndRendering(cmd);
    s->in_pass = 0;
}

static int rt_extent(const ExecState *s, VkExtent2D *e) {
    int any = 0;
    uint32_t w = UINT32_MAX, h = UINT32_MAX;
    for (int i = 0; i < s->rt.count; i++) {
        CvkTex *t = s->rt.col[i];
        if (!t) continue;
        if ((uint32_t)t->width < w) w = (uint32_t)t->width;
        if ((uint32_t)t->height < h) h = (uint32_t)t->height;
        any = 1;
    }
    if (s->rt.depth) {
        if ((uint32_t)s->rt.depth->width < w) w = (uint32_t)s->rt.depth->width;
        if ((uint32_t)s->rt.depth->height < h) h = (uint32_t)s->rt.depth->height;
        any = 1;
    }
    e->width = any ? w : 0;
    e->height = any ? h : 0;
    return any;
}

/* shortcut: level 0, layer 0 of each target (the texture's own view); views of other levels / layers come with M4 */
static int begin_pass(VkCommandBuffer cmd, ExecState *s) {
    if (s->in_pass) return 1;
    if (!s->have_rt) return 0;
    VkExtent2D ext;
    if (!rt_extent(s, &ext) || !ext.width || !ext.height) return 0;
    VkRenderingAttachmentInfo col[8];
    memset(col, 0, sizeof col);
    for (int i = 0; i < s->rt.count; i++) {
        CvkTex *t = s->rt.col[i];
        col[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        if (!t || !cvk_tex_image(t)) continue;           /* an empty slot: imageView stays VK_NULL_HANDLE */
        cvk_tex_sync(cmd, t);                            /* the pass loads the target: it must hold the guest texels */
        cvk_tex_drawn(t);
        cvk_tex_layout(cmd, t, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        col[i].imageView = t->view;
        col[i].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        col[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        col[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    VkRenderingAttachmentInfo ds = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    CvkTex *d = s->rt.depth;
    int have_d = d && cvk_tex_image(d);
    if (have_d) {
        cvk_tex_drawn(d);                                /* depth / stencil: only the GPU writes them (cvk_up.c) */
        cvk_tex_layout(cmd, d, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        ds.imageView = d->view;
        ds.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        ds.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        ds.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    s->area.offset.x = 0;
    s->area.offset.y = 0;
    s->area.extent = ext;
    VkRenderingInfo ri = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = s->area,
        .layerCount = 1,
        .colorAttachmentCount = (uint32_t)s->rt.count,
        .pColorAttachments = col,
        .pDepthAttachment = have_d && (d->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) ? &ds : NULL,
        .pStencilAttachment = have_d && (d->aspect & VK_IMAGE_ASPECT_STENCIL_BIT) ? &ds : NULL,
    };
    vkCmdBeginRendering(cmd, &ri);
    s->in_pass = 1;
    return 1;
}

static void op_clear_color(VkCommandBuffer cmd, ExecState *s, const CvkOp *o) {
    int idx = (int)o->a[0];
    if (idx < 0 || idx >= s->rt.count || !s->rt.col[idx] || !begin_pass(cmd, s)) return;
    VkClearAttachment ca = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .colorAttachment = (uint32_t)idx};
    memcpy(&ca.clearValue.color, o + 1, 16);           /* float, int or uint: the same 16 bytes */
    VkClearRect r = {.rect = s->area, .baseArrayLayer = 0, .layerCount = 1};
    vkCmdClearAttachments(cmd, 1, &ca, 1, &r);
}

static void op_clear_ds(VkCommandBuffer cmd, ExecState *s, const CvkOp *o) {
    CvkTex *d = s->rt.depth;
    if (!d || !begin_pass(cmd, s)) return;
    VkClearAttachment ca = {0};
    if (o->a[1]) ca.aspectMask |= d->aspect & VK_IMAGE_ASPECT_DEPTH_BIT;
    if (o->a[3]) ca.aspectMask |= d->aspect & VK_IMAGE_ASPECT_STENCIL_BIT;
    if (!ca.aspectMask) return;
    uint32_t bits = (uint32_t)o->a[0];
    memcpy(&ca.clearValue.depthStencil.depth, &bits, 4);
    ca.clearValue.depthStencil.stencil = (uint32_t)o->a[2] & 0xffu;
    VkClearRect r = {.rect = s->area, .baseArrayLayer = 0, .layerCount = 1};
    vkCmdClearAttachments(cmd, 1, &ca, 1, &r);
}

static void replay(VkCommandBuffer cmd, ExecState *s, const CvkCmdBuf *cb, int depth) {
    size_t pos = 0;
    while (pos + sizeof(CvkOp) <= cb->len) {
        const CvkOp *o = (const CvkOp *)(cb->data + pos);
        pos += sizeof(CvkOp) + ((o->blob + 7u) & ~7u);
        switch (o->op) {
        case CVK_OP_CALL: {
            const uint64_t *h = (const uint64_t *)(o + 1);
            for (uint64_t i = 0; i < o->a[0] && depth < 4; i++) {
                const CvkCmdBuf *sub = cvk_cmd_of(h[i]);
                if (sub && sub != cb) replay(cmd, s, sub, depth + 1);
            }
            break;
        }
        case CVK_OP_SET_RTS:
            end_pass(cmd, s);
            memcpy(&s->rt, o + 1, sizeof s->rt);
            s->have_rt = 1;
            break;
        case CVK_OP_CLEAR_COLOR:
            op_clear_color(cmd, s, o);
            break;
        case CVK_OP_CLEAR_DS:
            op_clear_ds(cmd, s, o);
            break;
        default:
            break;
        }
    }
}

static long g_submits;

void cvk_exec_submit(CvkCmdBuf *cb) {
    if (!cb || !cb->len || !g_cvk.dev) return;
    pthread_mutex_lock(&g_cvk.lock);
    VkCommandBuffer cmd = g_cvk.xcmd;
    vkResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(cmd, &bi);
    ExecState s;
    memset(&s, 0, sizeof s);
    replay(cmd, &s, cb, 0);
    end_pass(cmd, &s);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
    if (vkQueueSubmit(g_cvk.queue, 1, &si, g_cvk.xfence) == VK_SUCCESS) {
        vkWaitForFences(g_cvk.dev, 1, &g_cvk.xfence, VK_TRUE, UINT64_MAX);
        vkResetFences(g_cvk.dev, 1, &g_cvk.xfence);
    }
    cvk_up_reset();                                      /* the GPU has read the staging ring */
    g_submits++;
    pthread_mutex_unlock(&g_cvk.lock);
}
