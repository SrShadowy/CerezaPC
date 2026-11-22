/*
 * CerezaPC Vulkan Engine — GPU Vertex Buffer Cache & Culling Subsystem (Finding 140)
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 450 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "plat.h"

/* ---------------------------------------------------------------- [Recomps#1] finding 140: vertex buffers kept on the GPU
 * A draw's vertex streams went into the stream ring once per batch (the ring's range cache lives for one batch): 25-36 MB a
 * frame in a fight, 98 % of it the same bytes as the copy before (meshes nobody changes), 1-2.8 ms of the render thread a
 * frame at 120 fps. Now a stream of at least WT_VK_VRC_MIN bytes (4096) whose pages nobody wrote for two frames gets a
 * buffer of its own in video memory, filled once by the GPU from the ring (in the slot's command buffer `up`, submitted just
 * before the one being recorded, with a barrier at its end), and draws read it there while none of its pages is written.
 * Whether a page was written is asked once per batch, where the ring would have copied the stream again: write-watch
 * (nvn_gl.c), one question per 4 MB region for all the buffers in it, and the stamps of a buffer's own pages only when its
 * region had a write. A written stream goes back to the ring (its buffer is freed once the GPU is done with it) until it is
 * calm again; memory that is not write-watched stays on the ring. A buffer not drawn for 600 frames is freed.
 * WT_VK_VRC=0: every stream from the ring as before; =2 (test): the kept buffers in the ring's own memory type, filled by
 * the CPU, the path taken when the CPU can map video memory (resizable BAR, integrated GPUs); WT_VK_VRC_MB: the most memory
 * kept (512). A stream that overlaps a compute buffer goes to buf_ref (vrc_cb_touch); not used for a draw tagged by WT_DRAWTAG. */
uint64_t nvn_front_mem_region(const void *p, size_t n, int ask); uint64_t nvn_front_mem_stamp(const void *p, size_t n); uint64_t nvn_front_mem_now(void);      /* nvn_gl.c */
int nvn_front_draw_tag(void);
typedef struct { uint64_t addr, size, stamp, busy; LONG64 seen, used; VkBuffer buf; VMem mem; uint32_t gen; uint8_t state; } VRes;
enum { VR_FREE, VR_WATCH, VR_KEPT, VR_RING };       /* VR_WATCH: from the ring, its pages watched; VR_KEPT: from its own buffer; VR_RING: not write-watched */
#define VRC_N 16384
#define VRC_REG 4096
static VRes *g_vrc;
static struct { uint64_t key; uint32_t gen; int each; } g_vreg[VRC_REG];      /* key: region + 1; each: Windows cannot be asked about the region as a whole (the edge of an allocation): its buffers ask for themselves */
static struct { VkBuffer buf; VMem mem; uint64_t busy; } *g_vgar;
static int g_vrc_on = -1, g_vrc_direct, g_vrc_n, g_vrc_kept, g_nvgar, g_vgar_cap;
static uint64_t g_vrc_min, g_vrc_cap, g_vrc_bytes;
static LONG64 g_vrc_frame = -1, g_vrc_next, g_vs[16];
/* g_vs: 0/1 streams from kept buffers / the bytes the ring would have copied for them, 2/3 from the ring (watched), 4/5 from the ring (below the minimum), 6/7 from the
 * ring (not write-watched), 8 regions asked, 9 buffers asked page by page, 10 found written, 11/12 buffers / bytes made,
 * 13 freed after a write, 14 freed unused, 15 refused (memory cap, full table) */
static void vrc_init(void) {
    const char *e = getenv("WT_VK_VRC");
    g_vrc_on = e ? atoi(e) : 1;
    e = getenv("WT_VK_VRC_MIN"); g_vrc_min = e ? strtoull(e, NULL, 10) : 4096;
    e = getenv("WT_VK_VRC_MB"); g_vrc_cap = (e ? strtoull(e, NULL, 10) : 512) << 20;
    if (g_vrc_on <= 0) { g_vrc_on = 0; printf("nvn_vk_vrc: vertex buffers kept on the GPU: OFF (WT_VK_VRC=0), every stream from the stream ring\n"); return; }
    g_vrc_direct = g_vrc_on == 2 || (D.mp.memoryTypes[g_blk[R.ring_mem.block]->type].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    g_vrc = calloc(VRC_N, sizeof *g_vrc);
    printf("nvn_vk_vrc: vertex buffers kept on the GPU (finding 140): streams of %llu bytes and more, at most %llu MB, %s; WT_VK_VRC=0 = all from the stream ring\n",
           (unsigned long long)g_vrc_min, (unsigned long long)(g_vrc_cap >> 20), g_vrc_on == 2 ? "in the stream ring's memory type, filled by the CPU (WT_VK_VRC=2, a test)" :
           g_vrc_direct ? "in video memory the CPU can map (the stream ring's type), filled by the CPU" : "in video memory, filled by the GPU from the stream ring");
}
static VRes *vrc_find(uint64_t addr, uint64_t size) {      /* inserts a new key (VR_WATCH, never checked) */
    unsigned h = (unsigned)(((addr >> 4) ^ (size * 0x9E3779B1u)) * 2654435761u) >> 18;
    for (int probe = 0; probe < 32; probe++) {
        VRes *e = &g_vrc[(h + (unsigned)probe) & (VRC_N - 1)];
        if (e->state == VR_FREE) {
            if (g_vrc_n >= VRC_N * 3 / 4) return NULL;
            memset(e, 0, sizeof *e); e->addr = addr; e->size = size; e->state = VR_WATCH; e->seen = g_cur_frame; g_vrc_n++;
            return e;
        }
        if (e->addr == addr && e->size == size) return e;
    }
    return NULL;
}
static void vrc_drop(VRes *e) {                    /* the buffer is freed once the GPU no longer reads it (vrc_collect) */
    if (g_nvgar == g_vgar_cap) { g_vgar_cap = g_vgar_cap ? g_vgar_cap * 2 : 256; g_vgar = realloc(g_vgar, sizeof *g_vgar * (size_t)g_vgar_cap); }
    g_vgar[g_nvgar].buf = e->buf; g_vgar[g_nvgar].mem = e->mem; g_vgar[g_nvgar++].busy = e->busy;
    g_vrc_bytes -= e->size; g_vrc_kept--;
    e->buf = VK_NULL_HANDLE; e->state = VR_WATCH;
}
static void vrc_collect(void) {
    int n = 0;
    for (int i = 0; i < g_nvgar; i++) if (g_vgar[i].busy <= R.done) { vkDestroyBuffer(V.device, g_vgar[i].buf, NULL); vmem_free(g_vgar[i].mem); } else g_vgar[n++] = g_vgar[i];
    g_nvgar = n;
}
static void vrc_frame(void) {                      /* once a frame: frees; every 60 frames: buffers not drawn for 600 frames, the table */
    g_vrc_frame = g_cur_frame;
    if (g_nvgar) vrc_collect();
    if (g_cur_frame < g_vrc_next) return;
    g_vrc_next = g_cur_frame + 60;
    for (int i = 0; i < VRC_N; i++) if (g_vrc[i].state == VR_KEPT && g_cur_frame - g_vrc[i].used > 600) { vrc_drop(&g_vrc[i]); g_vs[14]++; }
    if (g_vrc_n > VRC_N / 2) {                     /* keys not used for 600 frames are forgotten */
        VRes *old = g_vrc;
        g_vrc = calloc(VRC_N, sizeof *g_vrc); g_vrc_n = 0;
        for (int i = 0; i < VRC_N; i++) {
            VRes *o = &old[i], *e;
            if (o->state == VR_FREE || (o->state != VR_KEPT && g_cur_frame - o->used > 600)) continue;
            if ((e = vrc_find(o->addr, o->size))) *e = *o; else if (o->state == VR_KEPT) vrc_drop(o);
        }
        free(old);
    }
}
/* 1 = a page of the stream was written since its stamp, 0 = not, -1 = the memory is not write-watched */
static int vrc_written(VRes *e) {
    uint64_t lo = e->addr, hi = e->addr + e->size - 1;
    int pages = 0;
    for (uint64_t r = lo >> 22; r <= hi >> 22 && pages < 2; r++) {
        unsigned h = (unsigned)((r * 0x9E3779B97F4A7C15ull) >> 52), i = 0;
        int probe;
        for (probe = 0; probe < 64; probe++) {
            i = (h + (unsigned)probe) & (VRC_REG - 1);
            if (g_vreg[i].key == r + 1) break;
            if (!g_vreg[i].key) { g_vreg[i].key = r + 1; break; }
        }
        if (probe == 64 || g_vreg[i].each) { pages = 2; break; }
        if (g_vreg[i].gen != R.gen) {              /* the region's first question in this batch */
            g_vs[8]++;
            if (!nvn_front_mem_region((void *)(uintptr_t)(r << 22), (size_t)4 << 20, 1)) { g_vreg[i].each = 1; pages = 2; break; }
            g_vreg[i].gen = R.gen;
        }
        if (nvn_front_mem_region((void *)(uintptr_t)(r << 22), (size_t)4 << 20, 0) > e->stamp) pages = 1;      /* the table: also what other questions found since */
    }
    if (!pages) return 0;
    g_vs[9]++;
    if (pages == 2) { uint64_t s = nvn_front_mem_newest(P(e->addr), (size_t)e->size); return !s ? -1 : s > e->stamp; }
    return nvn_front_mem_stamp(P(e->addr), (size_t)e->size) > e->stamp;
}
static VkCommandBuffer up_cmd(void) {              /* the copies of the slot being recorded, submitted before its command buffer */
    if (!R.recording) cmd_begin();
    Slot *s = &R.slot[R.cur];
    if (!s->up_rec) {
        VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VKC(vkResetCommandBuffer(s->up, 0));
        VKC(vkBeginCommandBuffer(s->up, &bi));
        s->up_rec = 1;
    }
    return s->up;
}
/* [witchtime] macOS: MoltenVK has no drawIndirectCount (Metal has no such draw), so every frame of a fight the render thread
 * read B3's culling counts on the CPU: a submit and a wait for all the GPU had queued in the middle of the replay
 * (indirect_src; 2.4 ms of a 9 ms frame at frame_rate = 120 on an M5 Pro). The stand-in: the draw's records go into the ring
 * as for the real call and are drawn with vkCmdDraw(Indexed)Indirect; a request (the record's instance count word in the
 * ring, the count's word in the compute buffer, the record's number) is kept per command buffer, and one compute dispatch in
 * the command buffer submitted just before it (up_cmd) zeroes the instance count of every record at or past its count.
 * What writes a count must therefore be in an earlier command buffer: a count draw after a dispatch or a storing draw of
 * the same command buffer submits first (as the CPU read did, without its wait). One compute buffer per command buffer;
 * another one submits. WT_VK_GPUCOUNT=2 takes this path on a device that has the real call (to compare the two). */
#define GCE_MAX 8192
static struct { VkPipeline pipe; VkPipelineLayout pl; VkDescriptorSetLayout dl; VkBuffer req[NSLOT], cnt; VMem reqm[NSLOT]; int ok; } GE;
static LONG64 g_gce_flushes, g_gce_reqs, g_gce_splits;
static int gce_init(void) {
    static const char src[] =
        "#version 450\n"
        "layout(local_size_x = 64) in;\n"
        "layout(set = 0, binding = 0) buffer Ring { uint r[]; };\n"
        "layout(set = 0, binding = 1) readonly buffer Cnt { uint c[]; };\n"
        "layout(set = 0, binding = 2) readonly buffer Req { uint q[]; };\n"
        "layout(push_constant) uniform PC { uint n; };\n"
        "void main() {\n"
        "    uint i = gl_GlobalInvocationID.x;\n"
        "    if (i < n && c[q[3u * i + 1u]] <= q[3u * i + 2u]) r[q[3u * i]] = 0u;\n"
        "}\n";
    if (GE.ok) return GE.ok > 0;
    GE.ok = -1;
    if (!D.has_push) return 0;
    VkDescriptorSetLayoutBinding lb[3];
    for (uint32_t i = 0; i < 3; i++) { VkDescriptorSetLayoutBinding b = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL}; lb[i] = b; }
    VkDescriptorSetLayoutCreateInfo li = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR; li.bindingCount = 3; li.pBindings = lb;
    VKC(vkCreateDescriptorSetLayout(V.device, &li, NULL, &GE.dl));
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 4};
    VkPipelineLayoutCreateInfo pli = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1; pli.pSetLayouts = &GE.dl; pli.pushConstantRangeCount = 1; pli.pPushConstantRanges = &pr;
    VKC(vkCreatePipelineLayout(V.device, &pli, NULL, &GE.pl));
    uint64_t h;
    VkShaderModule mod = module_from_glsl(5, src, "the stand-in for drawIndirectCount", &h);
    if (!mod) return 0;
    VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; ci.stage.module = mod; ci.stage.pName = "main"; ci.layout = GE.pl;
    VkResult r = vkCreateComputePipelines(V.device, g_pcache, 1, &ci, NULL, &GE.pipe);
    vkDestroyShaderModule(V.device, mod, NULL);
    if (r != VK_SUCCESS) return 0;
    for (int i = 0; i < NSLOT; i++) GE.req[i] = vbuf_new((uint64_t)GCE_MAX * 12, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &GE.reqm[i]);
    GE.ok = 1;
    return 1;
}
static int gce_room(CB *pc, unsigned n) { return !g_gce_n || (pc && GE.cnt == pc->buf && g_gce_n + (int)n <= GCE_MAX); }
static int gce_add(CB *pc, uint64_t param, uint64_t roff, unsigned n, unsigned sz) {      /* the draw of n records at roff in the ring takes its count from param; 0: it does not fit this command buffer */
    if (!R.recording || (g_gce_n && GE.cnt != pc->buf) || g_gce_n + (int)n > GCE_MAX || (roff & 3) || ((param - pc->addr) & 3)) { g_gce_splits++; return 0; }
    uint32_t *q = (uint32_t *)GE.reqm[R.cur].map + (size_t)g_gce_n * 3;
    for (unsigned k = 0; k < n; k++) { *q++ = (uint32_t)((roff + (uint64_t)k * sz + 4) >> 2); *q++ = (uint32_t)((param - pc->addr) >> 2); *q++ = k; }
    GE.cnt = pc->buf; g_gce_n += (int)n;
    return 1;
}
static void gce_flush(void) {                       /* cmd_submit: the requests of the command buffer that ends */
    VkCommandBuffer up = up_cmd();
    VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(up, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    VkDescriptorBufferInfo bi[3] = {{R.ring, 0, VK_WHOLE_SIZE}, {GE.cnt, 0, VK_WHOLE_SIZE}, {GE.req[R.cur], 0, VK_WHOLE_SIZE}};
    VkWriteDescriptorSet w[3];
    for (uint32_t i = 0; i < 3; i++) { VkWriteDescriptorSet x = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; x.dstBinding = i; x.descriptorCount = 1; x.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; x.pBufferInfo = &bi[i]; w[i] = x; }
    uint32_t n = (uint32_t)g_gce_n;
    vkCmdBindPipeline(up, VK_PIPELINE_BIND_POINT_COMPUTE, GE.pipe);
    vkCmdPushDescriptorSetKHR(up, VK_PIPELINE_BIND_POINT_COMPUTE, GE.pl, 0, 3, w);
    vkCmdPushConstants(up, GE.pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &n);
    vkCmdDispatch(up, (n + 63) / 64, 1, 1);
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_MEMORY_READ_BIT;
    vkCmdPipelineBarrier(up, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    g_gce_flushes++; g_gce_reqs += n; g_gce_n = 0;
}
static void vrc_fill(VRes *e) {
    if (g_vrc_bytes + e->size > g_vrc_cap) { g_vs[15]++; return; }
    uint64_t now = nvn_front_mem_now();            /* after the questions, before the copy: a page written from here on gets a newer stamp */
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    VkMemoryRequirements rq;
    VkFlags want = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    bi.size = e->size; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    bi.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | (g_vrc_direct ? 0 : VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    VKC(vkCreateBuffer(V.device, &bi, NULL, &e->buf));
    vkGetBufferMemoryRequirements(V.device, e->buf, &rq);
    if (g_vrc_direct) {
        uint32_t t = g_blk[R.ring_mem.block]->type;
        want = D.mp.memoryTypes[t].propertyFlags & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (rq.memoryTypeBits >> t & 1) rq.memoryTypeBits = 1u << t;
    } else
        for (uint32_t i = 0; i < D.mp.memoryTypeCount; i++)      /* video memory the CPU cannot map (not the 256 MB window) */
            if ((rq.memoryTypeBits >> i & 1) && (D.mp.memoryTypes[i].propertyFlags & (VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) { rq.memoryTypeBits = 1u << i; break; }
    e->mem = vmem_alloc(rq, want, 4);
    VKC(vkBindBufferMemory(V.device, e->buf, e->mem.mem, e->mem.off));
    if (g_vrc_direct) memcpy(e->mem.map, P(e->addr), (size_t)e->size);
    else {
        uint64_t off = ring_raw(P(e->addr), e->size);      /* first: a ring wrap submits */
        VkBufferCopy c = {off, 0, e->size};
        vkCmdCopyBuffer(up_cmd(), R.ring, e->buf, 1, &c);
    }
    e->busy = R.serial + 1;                        /* the submission the copy goes with */
    e->stamp = now; e->state = VR_KEPT;
    g_vrc_bytes += e->size; g_vrc_kept++; g_vs[11]++; g_vs[12] += (LONG64)e->size;
}
static int vrc_use(void) {
    if (g_vrc_on < 0) vrc_init();
    return g_vrc_on > 0 && !nvn_front_draw_tag();
}
/* [witchtime] 1 = the range overlaps a compute buffer of this batch or a kept one: buf_ref decides (it binds, syncs or lands it).
 * Any other vertex stream is guest memory only the CPU wrote (a landing writes it like the game does: write-watched), so
 * the kept vertex buffers serve it also while compute buffers are live (B3 dispatches every frame: before, every stream
 * went through the ring then, about 64 MB a frame in Tokyo). */
static int vrc_cb_touch(uint64_t addr, uint64_t size) {
    for (int i = 0; i < g_ngcp; i++) if (gcp_hits(i, addr, size)) return 1;      /* [witchtime] a GPU copy goes there: the ring, patched */
    if (g_cb_live && addr < g_live_hi && addr + size > g_live_lo && cb_overlap(addr, size)) return 1;
    if (g_cb_nkept && addr < g_kept_hi && addr + size > g_kept_lo && !cb_pf_skip(addr, size))
        for (int n = cb_kept_from(addr, size); n < g_kept_n && g_kept_key[n] < addr + size; n++) {
            CB *k = &g_cb[g_kept_idx[n]];
            if (k->state >= 3 && addr < k->addr + k->size && k->addr < addr + size) { cb_pf_hit(addr, size, "vrc_cb_touch"); return 1; }
        }
        if (g_cb_pf_mode == 2) for (int n = 0; n < g_kept_n; n++) {      /* test: the whole list finds nothing either */
            CB *k = &g_cb[g_kept_idx[n]]; static int said;
            if (k->state >= 3 && addr < k->addr + k->size && k->addr < addr + size && !said++) printf("nvn_vk_cbpf: FAILED: vrc_cb_touch: range %llx +%llx is in a kept buffer the sorted walk missed\n", (unsigned long long)addr, (unsigned long long)size);
        }
    return 0;
}
/* The vertex stream [addr, addr + size) of a draw: its kept buffer, else the ring. Returns the kept entry (NULL: the ring). */
static VRes *vrc_ref(uint64_t addr, uint64_t size, BufRef *b) {
    int first = 0;
    if (g_vrc_frame != g_cur_frame) vrc_frame();
    VRes *e = size >= g_vrc_min ? vrc_find(addr, size) : NULL;
    if (!e) { if (size < g_vrc_min) { g_vs[4]++; g_vs[5] += (LONG64)size; } else g_vs[15]++; }
    else if (e->state == VR_RING) { e->used = g_cur_frame; e = NULL; g_vs[6]++; g_vs[7] += (LONG64)size; }
    else {
        e->used = g_cur_frame;
        first = e->gen != R.gen;
        if (first) {                               /* its first use in this batch, where the ring would copy it again */
            int w = vrc_written(e);
            e->gen = R.gen;
            if (w < 0) { if (e->state == VR_KEPT) vrc_drop(e); e->state = VR_RING; }
            else if (w) {
                if (e->stamp) g_vs[10]++;
                if (e->state == VR_KEPT) { vrc_drop(e); g_vs[13]++; }
                e->seen = g_cur_frame; e->stamp = nvn_front_mem_now();
            } else if (e->state == VR_WATCH && g_cur_frame - e->seen >= 2) vrc_fill(e);
        }
        if (e->state == VR_RING) { e = NULL; g_vs[6]++; g_vs[7] += (LONG64)size; }
        else if (e->state != VR_KEPT) { e = NULL; g_vs[2]++; g_vs[3] += (LONG64)size; }
    }
    b->zero = 0; b->size = size;
    if (!e) { b->off = ring_put(addr, size); b->buf = R.ring; return NULL; }
    b->off = 0; b->buf = e->buf;
    g_vs[0]++; if (first) g_vs[1] += (LONG64)size;      /* bytes: what the ring would have copied (once per batch) */
    return e;
}
static void compute_pipe_make(VStage *v);
