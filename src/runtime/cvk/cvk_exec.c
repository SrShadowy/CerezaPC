/*
 * CerezaPC cvk — replay of recorded NVN command buffers into one Vulkan command buffer per submit.
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * The replay keeps the pass (the bound targets, dynamic rendering begun lazily at the first operation that needs it)
 * and the draw state (CvkDrawState, written by CVK_OP_SET / CVK_OP_DEFER). A target takes the guest texels before its
 * pass loads it (cvk_tex_sync) and counts as drawn after. Draws: cvk_draw.c.
 * The submit waits for the GPU (shortcut: synchronous execution; a fence ring replaces it when it is measured).
 */
#include <string.h>

#include "cvk_draw.h"

struct CvkPass {
    CvkRtsBlob rt;
    int have_rt, in_pass;
    VkRect2D area;
    VkImageView cview[8], dview;
    VkFormat cformat[8], dformat;
    int samples;
    float sx, sy;                   /* image pixels per game pixel of the targets (internal resolution scale) */
    CvkDrawState st;
};

/* the attachments of the bound targets; 0 when none can be drawn into */
static int attachments(CvkPass *p) {
    uint32_t w = UINT32_MAX, h = UINT32_MAX;
    int any = 0;
    p->samples = 1;
    for (int i = 0; i < p->rt.count; i++) {
        CvkTex *t = p->rt.col[i];
        VkExtent2D e;
        p->cview[i] = t ? cvk_tex_attach(t, p->rt.has_cview[i] ? &p->rt.cview[i] : NULL, &e, &p->cformat[i]) : VK_NULL_HANDLE;
        if (!p->cview[i]) {
            p->cformat[i] = VK_FORMAT_UNDEFINED;
            continue;
        }
        if (e.width < w) w = e.width;
        if (e.height < h) h = e.height;
        p->samples = t->samples;
        any = 1;
    }
    CvkTex *d = p->rt.depth;
    VkExtent2D e;
    p->dview = d ? cvk_tex_attach(d, p->rt.has_dview ? &p->rt.dview : NULL, &e, &p->dformat) : VK_NULL_HANDLE;
    if (p->dview) {
        if (e.width < w) w = e.width;
        if (e.height < h) h = e.height;
        p->samples = d->samples;
        any = 1;
    } else {
        p->dformat = VK_FORMAT_UNDEFINED;
    }
    p->area.offset.x = p->area.offset.y = 0;
    p->area.extent.width = any ? w : 0;
    p->area.extent.height = any ? h : 0;
    CvkTex *first = p->rt.count && p->cview[0] ? p->rt.col[0] : p->dview ? d : NULL;
    p->sx = p->sy = first ? first->scale : 1.0f;
    return any;
}

void cvk_pass_end(VkCommandBuffer cmd, CvkPass *p) {
    if (!p->in_pass) return;
    vkCmdEndRendering(cmd);
    p->in_pass = 0;
}

int cvk_pass_begin(VkCommandBuffer cmd, CvkPass *p) {
    if (p->in_pass) return 1;
    if (!p->have_rt || !p->area.extent.width || !p->area.extent.height) return 0;
    VkRenderingAttachmentInfo col[8];
    memset(col, 0, sizeof col);
    for (int i = 0; i < p->rt.count; i++) {
        CvkTex *t = p->rt.col[i];
        col[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        if (!p->cview[i]) continue;
        cvk_tex_sync(cmd, t);                            /* the pass loads the target: it must hold the guest texels */
        cvk_tex_drawn(t);
        cvk_tex_layout(cmd, t, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        col[i].imageView = p->cview[i];
        col[i].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        col[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        col[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    VkRenderingAttachmentInfo ds = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    CvkTex *d = p->rt.depth;
    if (p->dview) {
        cvk_tex_drawn(d);                                /* depth / stencil: only the GPU writes them (cvk_up.c) */
        cvk_tex_layout(cmd, d, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        ds.imageView = p->dview;
        ds.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        ds.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        ds.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    VkImageAspectFlags da = p->dview ? d->aspect : 0;
    VkRenderingInfo ri = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = p->area,
        .layerCount = 1,
        .colorAttachmentCount = (uint32_t)p->rt.count,
        .pColorAttachments = col,
        .pDepthAttachment = (da & VK_IMAGE_ASPECT_DEPTH_BIT) ? &ds : NULL,
        .pStencilAttachment = (da & VK_IMAGE_ASPECT_STENCIL_BIT) ? &ds : NULL,
    };
    vkCmdBeginRendering(cmd, &ri);
    p->in_pass = 1;
    return 1;
}

void cvk_pass_formats(const CvkPass *p, CvkPipeIn *in) {
    in->ncolor = p->rt.count;
    memcpy(in->color, p->cformat, sizeof in->color);
    in->depth = p->dformat;
    in->samples = p->samples;
}

int cvk_pass_uses(const CvkPass *p, const CvkTex *t) {
    for (int i = 0; i < p->rt.count; i++) {
        if (p->cview[i] && p->rt.col[i] == t) return 1;
    }
    return p->dview && p->rt.depth == t;
}

CvkTex *cvk_pass_target(const CvkPass *p) {
    return p->rt.count && p->cview[0] ? p->rt.col[0] : NULL;
}

void cvk_pass_scale(const CvkPass *p, float *sx, float *sy) {
    *sx = p->sx > 0 ? p->sx : 1.0f;
    *sy = p->sy > 0 ? p->sy : 1.0f;
}

VkExtent2D cvk_pass_extent(const CvkPass *p) {
    return p->area.extent;
}

static void op_clear_color(VkCommandBuffer cmd, CvkPass *p, const CvkOp *o) {
    int idx = (int)o->a[0];
    if (idx < 0 || idx >= p->rt.count || !p->cview[idx] || !cvk_pass_begin(cmd, p)) return;
    VkClearAttachment ca = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .colorAttachment = (uint32_t)idx};
    memcpy(&ca.clearValue.color, o + 1, 16);           /* float, int or uint: the same 16 bytes */
    VkClearRect r = {.rect = p->area, .baseArrayLayer = 0, .layerCount = 1};
    vkCmdClearAttachments(cmd, 1, &ca, 1, &r);
}

static void op_clear_ds(VkCommandBuffer cmd, CvkPass *p, const CvkOp *o) {
    CvkTex *d = p->rt.depth;
    if (!p->dview || !cvk_pass_begin(cmd, p)) return;
    VkClearAttachment ca = {0};
    if (o->a[1]) ca.aspectMask |= d->aspect & VK_IMAGE_ASPECT_DEPTH_BIT;
    if (o->a[3]) ca.aspectMask |= d->aspect & VK_IMAGE_ASPECT_STENCIL_BIT;
    if (!ca.aspectMask) return;
    uint32_t bits = (uint32_t)o->a[0];
    memcpy(&ca.clearValue.depthStencil.depth, &bits, 4);
    ca.clearValue.depthStencil.stencil = (uint32_t)o->a[2] & 0xffu;
    VkClearRect r = {.rect = p->area, .baseArrayLayer = 0, .layerCount = 1};
    vkCmdClearAttachments(cmd, 1, &ca, 1, &r);
}

/* NVN Barrier: everything written before is visible after (shortcut: one full barrier, outside a pass) */
static void op_barrier(VkCommandBuffer cmd, CvkPass *p) {
    if (p->in_pass) return;                              /* inside a pass the layouts already order target -> texture */
    VkMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                         .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, NULL, 0,
                         NULL);
}

/* a draw; an indirect one takes its arguments from guest memory now: arrays {count, instances, first, base instance},
 * elements {count, instances, first index, base vertex, base instance} */
static void draw_op(VkCommandBuffer cmd, CvkPass *p, const CvkDrawArgs *a) {
    if (!a->indirect) {
        cvk_draw(cmd, p, &p->st, a);
        return;
    }
    const uint32_t *w = (const uint32_t *)(uintptr_t)a->indirect;
    CvkDrawArgs d = *a;
    d.indirect = 0;
    d.count = w[0];
    d.instances = w[1];
    if (a->index_addr) {
        uint32_t isz = a->index_type == 0 ? 1 : a->index_type == 1 ? 2 : 4;
        d.index_addr = a->index_addr + (uint64_t)w[2] * isz;
        d.base_vertex = (int32_t)w[3];
        d.base_instance = w[4];
    } else {
        d.first = w[2];
        d.base_instance = w[3];
    }
    if (d.count && d.instances) cvk_draw(cmd, p, &p->st, &d);
}

static void replay(VkCommandBuffer cmd, CvkPass *p, const CvkCmdBuf *cb, int depth) {
    size_t pos = 0;
    while (pos + sizeof(CvkOp) <= cb->len) {
        const CvkOp *o = (const CvkOp *)(cb->data + pos);
        pos += sizeof(CvkOp) + ((o->blob + 7u) & ~7u);
        switch (o->op) {
        case CVK_OP_CALL: {
            const uint64_t *h = (const uint64_t *)(o + 1);
            for (uint64_t i = 0; i < o->a[0] && depth < 4; i++) {
                const CvkCmdBuf *sub = cvk_cmd_of(h[i]);
                if (sub && sub != cb) replay(cmd, p, sub, depth + 1);
            }
            break;
        }
        case CVK_OP_SET_RTS:
            cvk_pass_end(cmd, p);
            memcpy(&p->rt, o + 1, sizeof p->rt);
            p->have_rt = attachments(p);
            break;
        case CVK_OP_CLEAR_COLOR:
            op_clear_color(cmd, p, o);
            break;
        case CVK_OP_CLEAR_DS:
            op_clear_ds(cmd, p, o);
            break;
        case CVK_OP_SET:
            if (o->a[0] + o->blob <= sizeof p->st) memcpy((uint8_t *)&p->st + o->a[0], o + 1, o->blob);
            break;
        case CVK_OP_DEFER:
            if (o->a[0] + o->a[2] <= sizeof p->st && o->a[1] >= 0x1000)
                memcpy((uint8_t *)&p->st + o->a[0], (const void *)(uintptr_t)o->a[1], (size_t)o->a[2]);
            break;
        case CVK_OP_DRAW:
            if (!p->st.render_off) draw_op(cmd, p, (const CvkDrawArgs *)(o + 1));
            break;
        case CVK_OP_UBO_UPDATE:                          /* the GPU writes the bytes into the buffer at this point */
            memcpy((void *)(uintptr_t)o->a[0], o + 1, o->blob);
            cvk_watch_mark(o->a[0], o->blob);
            cvk_buf_invalidate();
            break;
        case CVK_OP_BARRIER:
            op_barrier(cmd, p);
            break;
        case CVK_OP_XFER:
            cvk_xfer_run(cmd, p, &p->st, o + 1);
            break;
        case CVK_OP_DISPATCH: {
            uint32_t g[3] = {(uint32_t)o->a[0], (uint32_t)o->a[1], (uint32_t)o->a[2]};
            if (o->a[3] >= 0x1000) memcpy(g, (const void *)(uintptr_t)o->a[3], 12);
            if (g[0] && g[1] && g[2]) cvk_dispatch(cmd, p, &p->st, g);
            break;
        }
        default:
            break;
        }
    }
}

static long g_submits;
static CvkPass g_pass;
static int g_pending[CVK_EXEC_SLOTS];    /* submits the GPU may still run: their rings and copy back wait for them */
static int g_cur_slot;

/* CVK_ASYNC (on unless CVK_ASYNC=0): 2 command/ring slots in flight; a submit waits only on the slot from 2 submits
 * ago (so CPU recording overlaps GPU work), or drains earlier where the game reads results (nvnSyncWait, nvnQueueFinish). */
static int async_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("CVK_ASYNC");
        on = !(e && e[0] == '0');
        LOG_I("CVK", "submits: %s", on ? "asynchronous (2 slots in flight; CVK_ASYNC=0: wait at each)"
                                       : "synchronous (CVK_ASYNC=0)");
    }
    return on;
}

/* with g_cvk.lock held: one slot's pending submit finished, shader writes merged back, its rings free */
static void finish_slot(int slot) {
    if (slot < 0 || slot >= CVK_EXEC_SLOTS || !g_pending[slot]) return;
    double t1 = cvk_now_ms();
    vkWaitForFences(g_cvk.dev, 1, &g_cvk.xfence[slot], VK_TRUE, UINT64_MAX);
    vkResetFences(g_cvk.dev, 1, &g_cvk.xfence[slot]);
    double t2 = cvk_now_ms();
    cvk_up_reset_slot(slot);                             /* GPU finished reading staging, buffers and descriptors of this slot */
    cvk_buf_reset_slot(slot);
    cvk_bind_reset_slot(slot);
    cvk_stall_add(CVK_STALL_GPU, t2 - t1);
    cvk_stall_add(CVK_STALL_AFTER, cvk_now_ms() - t2);
    g_pending[slot] = 0;
}

void cvk_exec_wait_slot(int slot) {
    finish_slot(slot);
}

void cvk_exec_drain_locked(void) {
    finish_slot(g_cur_slot);                             /* older submit first, then newer, preserving copy-back order */
    finish_slot(g_cur_slot ^ 1);
}

/* the game is about to read what the GPU wrote (a sync wait, a queue finish): drain pending submits first */
void cvk_exec_drain(void) {
    if (!g_cvk.dev) return;
    pthread_mutex_lock(&g_cvk.lock);
    cvk_exec_drain_locked();
    pthread_mutex_unlock(&g_cvk.lock);
}

void cvk_exec_submit(CvkCmdBuf *cb) {
    if (!cb || !cb->len || !g_cvk.dev) return;
    pthread_mutex_lock(&g_cvk.lock);
    int s = g_cur_slot;
    finish_slot(s);                                      /* recycle slot from 2 submits ago */
    if (!async_on()) finish_slot(s ^ 1);
    cvk_up_slot(s);
    cvk_buf_slot(s);
    cvk_bind_slot(s);
    VkCommandBuffer cmd = g_cvk.xcmd[s];
    vkResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(cmd, &bi);
    cvk_draw_submit_begin();
    g_pass.in_pass = 0;                                  /* a submit starts with no pass; targets and state stay bound */
    if (!g_submits) cvk_draw_state_reset(&g_pass.st);
    double t0 = cvk_now_ms();
    replay(cmd, &g_pass, cb, 0);
    cvk_pass_end(cmd, &g_pass);
    VkMemoryBarrier host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                            .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, NULL, 0, NULL);
    vkEndCommandBuffer(cmd);                             /* the barrier above: shader writes visible to cvk_buf_reset_slot */
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
    double t1 = cvk_now_ms();
    cvk_stall_add(CVK_STALL_RECORD, t1 - t0);
    if (vkQueueSubmit(g_cvk.queue, 1, &si, g_cvk.xfence[s]) == VK_SUCCESS) {
        g_pending[s] = 1;
        g_cur_slot = s ^ 1;
        if (!async_on()) finish_slot(s);
    } else {
        cvk_up_reset_slot(s);                            /* nothing went to the GPU: this slot's rings are free now */
        cvk_buf_reset_slot(s);
        cvk_bind_reset_slot(s);
    }
    g_submits++;
    pthread_mutex_unlock(&g_cvk.lock);
}
