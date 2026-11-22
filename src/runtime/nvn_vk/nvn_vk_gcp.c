/*
 * CerezaPC Vulkan Engine — GPU Buffer Copies & Overlays Subsystem
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 350 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "plat.h"

/* [witchtime] issues 132, 133: buffer copies the GPU makes. nvnCommandBufferCopyBufferToBuffer runs on the GPU in order; the
 * replay copied on the CPU, so a source in a compute buffer the GPU had not finished made the frame wait for it. B3 copies the
 * exposure its last frame's luminance pass wrote (32 bytes) into four views' constants at the start of every frame: a wait
 * for most of the last frame, every frame. Such a copy (from a kept buffer, at most 4 KB) is now an OVERLAY: guest memory
 * keeps its bytes for now; every copy of the destination into the ring (ring_put) is patched on the GPU from the source buffer,
 * in the slot's `up` command buffer after a barrier; and the bytes reach guest memory once the source's writer has finished
 * (gcp_settle_upto, oldest first, only the bytes nobody changed since, as the copy-back merge). Any other CPU read or write of
 * the destination, any change of the source buffer and the game's fence waits settle first, waiting if they must. Kept
 * vertex buffers do not take an overlaid range (vrc_cb_touch). WT_VK_GPUCOPY=0: off.
 * Issue 156: B3 dispatches into that luminance buffer again every frame, and "the source changes" meant a wait for the last
 * frame whenever the GPU was behind (a frame then cost replay plus GPU: 25 fps in the Chapter 1 ride on an RX 6800 XT). Now
 * the bytes move on the GPU instead (gcp_src_rewritten): the slot's `up` buffer, which runs before the dispatch, copies them
 * into a slot of a small side buffer, and the overlay reads that slot from this submission on. WT_VK_GPUCOPY_SIDE=0: off. */
#define GCP_N 32
#define GCP_SIDE 4096                              /* bytes per side slot = the largest overlay (gcp_add) */
typedef struct { uint64_t dst, size, soff, wserial, sserial; int src, side; uint8_t *snap; } GCopy;      /* side: slot of the side buffer, written by submission sserial; -1 none */
static GCopy g_gcp[GCP_N];
static int g_gpucopy = -1, g_gcp_busy, g_gcp_sideon = -1;
static LONG64 g_gcp_made, g_gcp_patches, g_gcp_waits, g_gcp_dropped, g_gcp_sides;
static VkBuffer g_gcp_sbuf;
static VMem g_gcp_smem;
static uint32_t g_gcp_sused;                       /* one bit per side slot */
static VkCommandBuffer up_cmd(void);
static int gcp_hits(int i, uint64_t addr, uint64_t size) { return addr < g_gcp[i].dst + g_gcp[i].size && g_gcp[i].dst < addr + size; }
static int gcp_sided(const GCopy *o) { return o->side >= 0 && R.serial >= o->sserial; }      /* the copy into its side slot was submitted: the source buffer no longer holds its bytes */
static volatile uint64_t g_gcp_min = ~0ull;         /* the oldest writer among the copies not settled (nvn_vk_sync_done, any thread) */
static void gcp_min(void) { uint64_t m = ~0ull; for (int i = 0; i < g_ngcp; i++) if (g_gcp[i].wserial < m) m = g_gcp[i].wserial; g_gcp_min = m; }
static void gcp_remove(int i) { free(g_gcp[i].snap); if (g_gcp[i].side >= 0) g_gcp_sused &= ~(1u << g_gcp[i].side); memmove(&g_gcp[i], &g_gcp[i + 1], (size_t)(g_ngcp - i - 1) * sizeof g_gcp[0]); g_ngcp--; gcp_min(); }
static void gcp_settle_upto(int last, int wait) {  /* overlays 0..last reach guest memory, oldest first; wait 0: only while their source's writer has finished */
    if (g_gcp_busy) return;                        /* a wait below can come back here (slot_wait does not, cb_poll does) */
    g_gcp_busy = 1;
    for (; g_ngcp && last >= 0; last--) {
        GCopy *o = &g_gcp[0];
        int sided = gcp_sided(o);                  /* else the source buffer still holds the bytes (a side copy not submitted yet has not run) */
        uint64_t need = sided ? o->sserial : o->wserial;
        if (R.done < need) {
            if (!wait) break;
            for (int i = 0; i < NSLOT; i++) if (R.slot[i].pending && R.slot[i].serial <= need) slot_wait(&R.slot[i]);
            if (R.done < need) R.done = need;      /* submitted (its batch has ended) and every slot up to it has finished */
            g_gcp_waits++;
        }
        uint8_t *g = P(o->dst);
        const uint8_t *m = sided ? (const uint8_t *)g_gcp_smem.map + (uint64_t)o->side * GCP_SIDE : (const uint8_t *)g_cb[o->src].mem.map + o->soff;
        for (uint64_t k = 0; k < o->size; k++) if (g[k] == o->snap[k]) g[k] = m[k];      /* a byte the game changed since stays the game's */
        R.gen++;                                   /* guest memory changed: ranges are streamed again */
        gcp_remove(0);
    }
    g_gcp_busy = 0;
}
static void gcp_settle_done(void) { if (g_ngcp) gcp_settle_upto(g_ngcp - 1, 0); }
static void gcp_touch(uint64_t addr, uint64_t size) {      /* the CPU reads or writes the range: what GPU copies put there gets there first */
    int last = -1;
    for (int i = 0; i < g_ngcp; i++) if (gcp_hits(i, addr, size)) last = i;
    if (last >= 0) gcp_settle_upto(last, 1);
}
static void gcp_overwritten(uint64_t addr, uint64_t size) {      /* the CPU writes every byte of the range: copies that only went there are dropped */
    for (int i = g_ngcp - 1; i >= 0; i--) if (g_gcp[i].dst >= addr && g_gcp[i].dst + g_gcp[i].size <= addr + size) { gcp_remove(i); g_gcp_dropped++; }
    gcp_touch(addr, size);
}
static void gcp_src_changes(const CB *c) {         /* the source buffer is about to change or go: what was copied from it settles */
    int last = -1, idx = (int)(c - g_cb);
    for (int i = 0; i < g_ngcp; i++) if (g_gcp[i].src == idx && !gcp_sided(&g_gcp[i])) last = i;
    if (last >= 0) gcp_settle_upto(last, 1);
}
static void gcp_up_barrier(Slot *sl, VkCommandBuffer up) {      /* once per `up` buffer: the source's writer is in an earlier submission */
    if (sl->up_ovl) return;
    VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(up, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    sl->up_ovl = 1;
}
/* Issue 156: compute is about to write a kept buffer again (cb_new). Overlays the GPU has not finished keep their bytes
 * without a wait: copied into side slots by `up`, which runs before this command buffer's dispatch. What cannot move
 * (switch off, no free slot, a writer not submitted) settles with the wait, as before. */
static void gcp_src_rewritten(const CB *c) {
    int idx = (int)(c - g_cb), n = 0;
    gcp_settle_done();                             /* what the GPU has finished needs no slot */
    if (g_gcp_sideon < 0) g_gcp_sideon = !(getenv("WT_VK_GPUCOPY_SIDE") && !atoi(getenv("WT_VK_GPUCOPY_SIDE")));
    for (int i = 0; i < g_ngcp; i++) if (g_gcp[i].src == idx && g_gcp[i].side < 0) n++;
    if (!n) return;
    if (!g_gcp_sideon || c->wserial > R.serial || n > GCP_N - __builtin_popcount(g_gcp_sused)) { gcp_src_changes(c); return; }
    if (!g_gcp_sbuf) g_gcp_sbuf = vbuf_new((uint64_t)GCP_N * GCP_SIDE, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, &g_gcp_smem);
    VkCommandBuffer up = up_cmd();
    gcp_up_barrier(&R.slot[R.cur], up);
    for (int i = 0; i < g_ngcp; i++) {
        GCopy *o = &g_gcp[i];
        if (o->src != idx || o->side >= 0) continue;
        o->side = __builtin_ctz(~g_gcp_sused); g_gcp_sused |= 1u << o->side;
        o->sserial = R.serial + 1;                 /* the number the command buffer being recorded gets at its submission */
        VkBufferCopy r = {o->soff, (uint64_t)o->side * GCP_SIDE, o->size};
        vkCmdCopyBuffer(up, c->buf, g_gcp_sbuf, 1, &r);
        g_gcp_sides++;
    }
    VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};      /* gcp_patch reads the slots later in this `up` */
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(up, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
}
static int gcp_add(uint64_t src, uint64_t dst, uint64_t size) {      /* 1 = the copy is an overlay (and nothing else is to be done) */
    if (g_gpucopy < 0) g_gpucopy = !(getenv("WT_VK_GPUCOPY") && !atoi(getenv("WT_VK_GPUCOPY")));
    if (!g_gpucopy || !size || size > 4096 || g_ngcp == GCP_N || !g_cb_nkept || g_cb_keep != 1 || (src < dst + size && dst < src + size)) return 0;
    CB *s = NULL;
    for (int i = 0; i < CB_N && !s; i++) if (g_cb[i].state == 3 && src >= g_cb[i].addr && src + size <= g_cb[i].addr + g_cb[i].size) s = &g_cb[i];
    if (!s || R.done >= s->wserial || cb_kept_wrote(s)) return 0;      /* no kept buffer holds the source, the GPU has finished it, or the game wrote into it (landed with the merge): the CPU copies at once */
    for (int i = 0; i < NSLOT; i++) if (R.slot[i].pending && R.slot[i].serial <= s->wserial && vkGetFenceStatus(V.device, R.slot[i].fence) == VK_SUCCESS) slot_wait(&R.slot[i]);
    if (R.done >= s->wserial) return 0;
    if (g_cb_live && cb_overlap(dst, size)) return 0;      /* the destination is a compute buffer's of this batch */
    for (int i = 0; i < CB_N; i++) if (g_cb[i].state >= 3 && dst < g_cb[i].addr + g_cb[i].size && g_cb[i].addr < dst + size) return 0;      /* or a kept one's */
    for (int i = 0; i < g_ngcp; i++) if (gcp_hits(i, src, size)) return 0;      /* the source is another copy's destination */
    GCopy *o = &g_gcp[g_ngcp++];
    o->dst = dst; o->size = size; o->src = (int)(s - g_cb); o->soff = src - s->addr; o->wserial = s->wserial; o->side = -1; o->sserial = 0;
    o->snap = malloc((size_t)size); memcpy(o->snap, P(dst), (size_t)size);
    gcp_min();
    g_gcp_made++;
    R.gen++;                                       /* the range is streamed again, now with the patch */
    return 1;
}
static void gcp_patch(uint64_t addr, uint64_t size, uint64_t off) {      /* ring_put copied [addr, +size) to the ring at off: the GPU copies go over it */
    for (int i = 0; i < g_ngcp; i++) {
        if (!gcp_hits(i, addr, size)) continue;
        GCopy *o = &g_gcp[i];
        uint64_t x0 = o->dst > addr ? o->dst : addr, x1 = o->dst + o->size < addr + size ? o->dst + o->size : addr + size;
        VkCommandBuffer up = up_cmd();
        Slot *sl = &R.slot[R.cur];
        gcp_up_barrier(sl, up);
        if (o->side >= 0) {                        /* its bytes are in the side slot: written earlier in this `up` or by an earlier submission */
            VkBufferCopy r = {(uint64_t)o->side * GCP_SIDE + (x0 - o->dst), off + (x0 - addr), x1 - x0};
            vkCmdCopyBuffer(up, g_gcp_sbuf, R.ring, 1, &r);
            g_gcp_patches++;
            continue;
        }
        VkBufferCopy r = {o->soff + (x0 - o->dst), off + (x0 - addr), x1 - x0};
        vkCmdCopyBuffer(up, g_cb[o->src].buf, R.ring, 1, &r);
        g_cb[o->src].touch = 1;                    /* named by a command of this batch: not given out before it has run (cb_kept_land, cb_kept_discard) */
        g_gcp_patches++;
    }
}
/* WT_VK_CBKEEP: a kept buffer's bytes go to guest memory and the entry is free (see the comment at g_cb_keep). The batch
 * that used it last has finished (it became "kept" only then, or cb_kept_ready waits for it); its Vulkan buffer is not
 * given out again before the submission that ended that batch has finished (busy). */
