/*
 * CerezaPC Vulkan Engine — GPU Checkpoints and Device Fault Diagnostics
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 350 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#include <stdio.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

/* [issue 26] WT_VK_CHECKPOINTS=1: a GPU that hangs (VK_ERROR_DEVICE_LOST after the 20 s fence wait) on NVIDIA's Windows driver,
 * where this machine has none. Before every draw and dispatch a checkpoint (VK_NV_device_diagnostic_checkpoints) whose marker is
 * the number of a record of the frame and the stages (hb: the hash of the machine code and constants, the same on any machine);
 * when the device is lost, the last markers the GPU passed per pipeline stage and the record after them are printed: the draw
 * that never finished is at or just after them. */
static PFN_vkCmdSetCheckpointNV vkCmdSetCheckpointNV_;
static PFN_vkGetQueueCheckpointDataNV vkGetQueueCheckpointDataNV_;
#define CK_N 8192
typedef struct { long long frame; uint32_t draw; uint8_t kind; uint64_t hb[3]; } CkRec;
static CkRec g_ck[CK_N];
static uint32_t g_ckn;                             /* records made; marker = 1 + the record's number */
static void ckpt(int kind, const VStage *a, const VStage *b, const VStage *c) {
    if (!g_ck_on || !vkCmdSetCheckpointNV_ || !R.cmd) return;
    uint32_t i = g_ckn++ % CK_N;
    g_ck[i].frame = nvn_front_frame_next(); g_ck[i].draw = (uint32_t)R.frame_draws; g_ck[i].kind = (uint8_t)kind;
    g_ck[i].hb[0] = a ? a->hb : 0; g_ck[i].hb[1] = b ? b->hb : 0; g_ck[i].hb[2] = c ? c->hb : 0;
    vkCmdSetCheckpointNV_(R.cmd, (void *)(uintptr_t)g_ckn);
}
static void ckpt_print(const char *what, uint32_t m) {
    if (!m || m > g_ckn || g_ckn - m >= CK_N) { printf("  %s: marker %u (no record)\n", what, m); return; }
    const CkRec *k = &g_ck[(m - 1) % CK_N];
    printf("  %s: marker %u of %u: frame %lld, draw %u of the frame, %s, stages hb %016llx %016llx %016llx\n", what, m, g_ckn, k->frame, k->draw,
           k->kind == 3 ? "before an FSR pass (stages hb = the pass: 0 motion vectors, 1 prepare inputs, 2 luma pyramid, 3 shading change pyramid, 4 shading change, 5 reactivity, 6 luma instability, 7 accumulate, then its blit)" :
           k->kind == 2 ? "END of that draw or dispatch" : k->kind ? "before a compute dispatch" : k->hb[2] ? "before a draw (vertex, fragment, tessellation evaluation)" : "before a draw (vertex, fragment)", (unsigned long long)k->hb[0], (unsigned long long)k->hb[1], (unsigned long long)k->hb[2]);
}
static void ckpt_dump(void) {
    if (!g_ck_on || !vkGetQueueCheckpointDataNV_) return;
    VkCheckpointDataNV d[32];
    uint32_t n = 0;
    vkGetQueueCheckpointDataNV_(V.queue, &n, NULL);
    if (n > 32) n = 32;
    for (uint32_t i = 0; i < n; i++) { d[i].sType = VK_STRUCTURE_TYPE_CHECKPOINT_DATA_NV; d[i].pNext = NULL; }
    vkGetQueueCheckpointDataNV_(V.queue, &n, d);
    printf("nvn_vk_checkpoints: the device is lost or stuck; %u checkpoint(s) the GPU passed last (pipeline stage: marker):\n", n);
    uint32_t lo = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t m = (uint32_t)(uintptr_t)d[i].pCheckpointMarker;
        char what[64]; snprintf(what, sizeof what, "passed at pipeline stage 0x%x", (unsigned)d[i].stage);
        ckpt_print(what, m);
        if (m && (!lo || m < lo)) lo = m;
    }
    /* Markers stand before each draw / dispatch and at its end (kind 2). Everything before the oldest marker passed has finished
     * (#26: the next draw was blamed). A "before" marker: the GPU is in that draw; an "end" marker: in the commands after it
     * (copies, clears, barriers, a pass change) or at the start of the next one. */
    if (lo && lo <= g_ckn && g_ckn - lo < CK_N) {
        if (g_ck[(lo - 1) % CK_N].kind != 2) ckpt_print("STOPPED IN this draw or dispatch (the oldest marker passed is the one before it)", lo);
        else { ckpt_print("STOPPED AFTER the end of this draw or dispatch, in the commands that follow it, before", lo); ckpt_print("the next marker", lo + 1); }
    }
    fflush(stdout);
}
/* [issue 140] vk_fatal on VK_ERROR_DEVICE_LOST: the driver's own account (VK_EXT_device_fault: NVIDIA since 552.93, RADV),
 * the kind of fault and the GPU address, with no switch to set first. */
static void fault_dump(void) {
    if (!V.device) return;
    PFN_vkGetDeviceFaultInfoEXT get = D.has_fault ? (PFN_vkGetDeviceFaultInfoEXT)vkGetDeviceProcAddr(V.device, "vkGetDeviceFaultInfoEXT") : NULL;
    VkDeviceFaultCountsEXT n = {VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT};
    if (!get || get(V.device, &n, NULL) != VK_SUCCESS) { printf("nvn_vk_fault: no fault report (%s)\n", D.has_fault ? "the driver gave none" : "the driver has no VK_EXT_device_fault"); fflush(stdout); return; }
    VkDeviceFaultAddressInfoEXT a[16]; VkDeviceFaultVendorInfoEXT v[16];
    VkDeviceFaultInfoEXT fi = {VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT};
    if (n.addressInfoCount > 16) n.addressInfoCount = 16;
    if (n.vendorInfoCount > 16) n.vendorInfoCount = 16;
    n.vendorBinarySize = 0; fi.pAddressInfos = a; fi.pVendorInfos = v;
    VkResult r = get(V.device, &n, &fi);
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) { printf("nvn_vk_fault: no fault report (%s)\n", vk_result_name(r)); fflush(stdout); return; }
    static const char *k[7] = {"none", "READ of an invalid address", "WRITE to an invalid address", "EXECUTE of an invalid address", "instruction pointer unknown", "instruction pointer invalid", "instruction pointer of the fault"};
    printf("nvn_vk_fault: the driver's report of the lost device: \"%s\", %u address(es), %u vendor record(s)\n", fi.description, n.addressInfoCount, n.vendorInfoCount);
    for (uint32_t i = 0; i < n.addressInfoCount; i++)
        printf("  %s: GPU address 0x%llx (within 0x%llx)\n", (unsigned)a[i].addressType < 7 ? k[a[i].addressType] : "?", (unsigned long long)a[i].reportedAddress, (unsigned long long)a[i].addressPrecision);
    for (uint32_t i = 0; i < n.vendorInfoCount; i++)
        printf("  vendor: \"%s\", code 0x%llx, data 0x%llx\n", v[i].description, (unsigned long long)v[i].vendorFaultCode, (unsigned long long)v[i].vendorFaultData);
    fflush(stdout);
}
