/*
 * CerezaPC Vulkan Engine — Command Buffers & Batching Subsystem
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 450 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "plat.h"

/* [Recomps#1] NVN counter type 1 (SAMPLES_PASSED) as Vulkan occlusion queries. NVN counts from ResetCounter to each
 * ReportCounter across any number of passes, and the GPU writes the NVNcounterData {count, timestamp} when it reaches the
 * report. A Vulkan query must begin and end inside one render pass instance, so while the counter runs every render pass
 * gets its own query (begun after vkCmdBeginRendering, ended before vkCmdEndRendering, and ended / begun again around a
 * report inside a pass). Each command-buffer slot keeps the counter events in recording order (query, reset, report); when
 * its fence has signalled (slot_wait, in submission order), the events are replayed on the host: query results are added
 * to the running count, a reset clears it, a report writes it to guest memory. So nothing waits for the GPU at a report,
 * and a report is in guest memory before any sync that follows it on the queue is seen as signalled. */
#define OQ_MAX 512
#define OQ_EV_MAX 1024
enum { OQ_EV_RESET = -1, OQ_EV_REPORT = -2 };
typedef struct { int q; uint64_t addr; } OqEv;
static VkQueryPool g_oq_pool;
static int g_oq_on, g_oq_open = -1;               /* the counter runs; the query open in the current pass (-1 none) */
static int g_oq_used[NSLOT];                      /* queries of each slot used since its reset */
static OqEv g_oq_ev[NSLOT][OQ_EV_MAX];
static int g_oq_nev[NSLOT];
static uint64_t g_oq_run;                         /* the counter as the GPU has reached it */
static LONG64 g_oq_queries, g_oq_reports, g_oq_lost;
static int oq_event(int q, uint64_t addr) {
    if (g_oq_nev[R.cur] == OQ_EV_MAX) { g_oq_lost++; return 0; }
    OqEv *e = &g_oq_ev[R.cur][g_oq_nev[R.cur]++];
    e->q = q; e->addr = addr;
    return 1;
}
static void oq_begin(void) {
    if (!g_oq_on || g_oq_open >= 0 || !R.in_pass) return;
    if (!g_oq_pool) {
        VkQueryPoolCreateInfo qi = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; qi.queryType = VK_QUERY_TYPE_OCCLUSION; qi.queryCount = NSLOT * OQ_MAX;
        if (!D.f12.hostQueryReset) { nvn_vk_missing("SAMPLES_PASSED counters on a GPU without hostQueryReset"); return; }
        VKC(vkCreateQueryPool(V.device, &qi, NULL, &g_oq_pool)); vkResetQueryPool(V.device, g_oq_pool, 0, NSLOT * OQ_MAX);
    }
    if (g_oq_used[R.cur] == OQ_MAX || !oq_event(g_oq_used[R.cur], 0)) { g_oq_lost++; return; }
    g_oq_open = g_oq_used[R.cur]++;
    vkCmdBeginQuery(R.cmd, g_oq_pool, (uint32_t)(R.cur * OQ_MAX + g_oq_open), D.f2.features.occlusionQueryPrecise ? VK_QUERY_CONTROL_PRECISE_BIT : 0);
    g_oq_queries++;
}
static void oq_end(void) {
    if (g_oq_open < 0) return;
    vkCmdEndQuery(R.cmd, g_oq_pool, (uint32_t)(R.cur * OQ_MAX + g_oq_open));
    g_oq_open = -1;
}
static uint64_t vk_now_ns(void);
static void oq_poll(void);
static void oq_land(int si) {                     /* slot_wait: the slot's GPU work has finished */
    int n = g_oq_used[si];
    static uint64_t r[OQ_MAX];
    if (!g_oq_nev[si]) return;
    if (n && vkGetQueryPoolResults(V.device, g_oq_pool, (uint32_t)(si * OQ_MAX), (uint32_t)n, sizeof r[0] * (size_t)n, r, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) != VK_SUCCESS)
        memset(r, 0, sizeof r[0] * (size_t)n);
    for (int i = 0; i < g_oq_nev[si]; i++) {
        OqEv *e = &g_oq_ev[si][i];
        if (e->q >= 0) g_oq_run += r[e->q];
        else if (e->q == OQ_EV_RESET) g_oq_run = 0;
        else if (e->addr) { uint64_t d[2] = {g_oq_run, vk_now_ns()}; memcpy((void *)(uintptr_t)e->addr, d, 16); R.gen++; }
    }
    g_oq_nev[si] = 0;
}
/* [Recomps#1] findings 118-119: texels the game reads on the CPU. On the Switch the GPU writes a texture's memory and the CPU can map
 * its pool and read it: Bayonetta 2 downsamples its linear depth into a pitch-linear (flag 0x10) 1280x720 R32F texture every frame
 * and reads it (game 0x710098919c) to size its shadow cascades, and a 32x32 RGBA8 one (its first texel: the scene brightness for the auto-exposure, game 0x7100ebb0dc). Our images live in Vulkan
 * only, so the game read zeros (character shadows collapsed to 0-1 unit, the exposure stayed at its minimum). After a copy or downsample INTO a pitch-linear texture
 * (lr_record, above exec) its level 0 is copied into a host buffer in the same command buffer (a scaled image through a game-size
 * temporary first); the texels land in the texture's guest memory when that command buffer has finished: slot_wait, in submission
 * order, so before any sync that follows it is seen as signalled (as the counter reports above), or earlier through oq_poll.
 * Never waits for the GPU. WT_VK_LINREAD=0: off (as before finding 118); =2: synchronous (the finding's first test). */
#ifndef VK_LINREAD_DEFAULT
#define VK_LINREAD_DEFAULT 1
#endif
#define LR_MAX 16
typedef struct { Tex *t; uint8_t *dst; VkBuffer buf; VMem mem; uint64_t size; int w, h, bpb; int64_t stride; } LrEv;
static LrEv g_lr_ev[NSLOT][LR_MAX];
static int g_lr_nev[NSLOT];
static struct { VkBuffer buf; VMem mem; uint64_t size; } g_lr_free[16];      /* host buffers whose texels have landed, for the next read-back of that size */
static int g_lr_nfree;
static LONG64 g_lr_recorded, g_lr_landed, g_lr_bytes, g_lr_dropped, g_lr_skipped, g_lr_full, g_lr_land_tk;
static LONG64 tk(void);
static void lr_land(int si) {                     /* slot_wait: the slot's GPU work has finished */
    if (!g_lr_nev[si]) return;
    LONG64 t0 = tk();
    for (int i = 0; i < g_lr_nev[si]; i++) {
        LrEv *e = &g_lr_ev[si][i];
        if (e->t && !e->t->dead && e->dst) {      /* vk_drop clears t when the game finalizes the texture: its memory may be in use again */
            const uint8_t *src = e->mem.map;
            for (int y = 0; y < e->h; y++) memcpy(e->dst + (size_t)y * (size_t)e->stride, src + (size_t)y * (size_t)e->stride, (size_t)e->w * (size_t)e->bpb);
            g_lr_landed++; g_lr_bytes += (LONG64)e->w * e->bpb * e->h;
            R.gen++;                              /* guest memory changed: ranges are streamed again */
        } else g_lr_dropped++;
        if (g_lr_nfree < 16) { g_lr_free[g_lr_nfree].buf = e->buf; g_lr_free[g_lr_nfree].mem = e->mem; g_lr_free[g_lr_nfree++].size = e->size; }
        else { vkDestroyBuffer(V.device, e->buf, NULL); vmem_free(e->mem); }
    }
    g_lr_nev[si] = 0;
    g_lr_land_tk += tk() - t0;
}
static void lr_forget(Tex *t) {                    /* vk_drop: the texture is finalized; its pending read-backs must not land */
    for (int si = 0; si < NSLOT; si++) for (int i = 0; i < g_lr_nev[si]; i++) if (g_lr_ev[si][i].t == t) g_lr_ev[si][i].t = NULL;
}
static void oq_slot_reset(int si) {               /* cmd_begin, after the slot's fence: the slot's queries are reset in its new command buffer */
    if (g_oq_pool && g_oq_used[si]) vkCmdResetQueryPool(R.slot[si].cmd, g_oq_pool, (uint32_t)(si * OQ_MAX), OQ_MAX);
    g_oq_used[si] = 0; g_oq_nev[si] = 0;
}
static int framelog_on(void);                      /* [witchtime] TEST ONLY: WT_VK_FRAMELOG (below) */
/* [witchtime] TEST ONLY: WT_VK_PRIMLOG=<first>,<last>: per frame in the range, the draws and the vertices / indices submitted
 * (direct draws; the instances counted): a model's level of detail shows in the index count (lod_bias) */
long long nvn_front_frame_next(void);
static void primlog_add(int indexed, uint64_t n) {
    static long long a = -2, b, fr = -1; static uint64_t cnt[2], draws;
    if (a == -2) { const char *e = getenv("WT_VK_PRIMLOG"); a = -1; if (e) { a = atoll(e); b = strchr(e, ',') ? atoll(strchr(e, ',') + 1) : a; } }
    if (a < 0) return;
    long long f = nvn_front_frame_next();
    if (f != fr) { if (fr >= a && fr <= b) printf("primlog: TEST: frame %lld: %llu draws, %llu vertices, %llu indices\n", fr, (unsigned long long)draws, (unsigned long long)cnt[0], (unsigned long long)cnt[1]); fr = f; cnt[0] = cnt[1] = draws = 0; }
    cnt[indexed] += n; draws++;
}
static int g_dump_on;                            /* [Recomps#1] TEST ONLY: WT_VK_DUMPTEX (dump_pass_end, defined above save_bmp_vk) */
static void dump_pass_end(void);
static void dump_pass_begin(int w, int h);
static void dump_tex_op(Tex *s, Tex *d, const char *what);
static void storage_barrier(void) {                /* [witchtime] shader writes to storage images are seen by everything after */
    VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(R.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
}
#ifndef _WIN32
#include <dlfcn.h>
#endif
/* [witchtime] TEST ONLY: WT_VK_PASSWHY=1: the passes ended, counted by the return address of pass_end's caller (exit: the top 16;
 * addr2line -f -e build/witch-time-game <address> names the site) */
static struct { void *ra; LONG64 n; } g_pw[64];
static int g_pw_on = -1;
static void passwhy_note(void *ra) {
    if (g_pw_on < 0) g_pw_on = getenv("WT_VK_PASSWHY") != NULL;
    if (!g_pw_on) return;
    for (int i = 0; i < 64; i++) { if (g_pw[i].ra == ra) { g_pw[i].n++; return; } if (!g_pw[i].ra) { g_pw[i].ra = ra; g_pw[i].n = 1; return; } }
}
static void passwhy_report(void) {
    if (g_pw_on <= 0) return;
    for (int k = 0; k < 16; k++) {
        int best = -1;
        for (int i = 0; i < 64; i++) if (g_pw[i].ra && (best < 0 || g_pw[i].n > g_pw[best].n)) best = i;
        if (best < 0 || !g_pw[best].n) break;
        uintptr_t off = (uintptr_t)g_pw[best].ra;
#ifndef _WIN32
        { Dl_info di; if (dladdr(g_pw[best].ra, &di) && di.dli_fbase) off -= (uintptr_t)di.dli_fbase; }
#endif
        printf("nvn_vk_passwhy: TEST: %lld passes ended from +0x%llx\n", (long long)g_pw[best].n, (unsigned long long)off); g_pw[best].n = 0;
    }
}
__attribute__((noinline)) static void pass_end(void) { if (R.in_pass) { passwhy_note(__builtin_return_address(0)); oq_end(); vkCmdEndRendering(R.cmd); R.in_pass = 0; if (g_dump_on) dump_pass_end(); if (R.pass_stores) { R.pass_stores = 0; storage_barrier(); } } }
static LONG64 g_tm[12];                          /* ticks: 0 wait for a submission, 1 copy-back, 2 dispatch, 3 batch replay, 4 present, 5 pipelines, 6 modules, 7 copy-back wait at batch start, 8 draw preparation */
static LONG64 tk(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
/* Session 5, WT_VK_GPUTIME=1: two timestamp queries per command buffer (written at its first and after its last command),
 * read when the buffer has finished; "nvn_vk_gpu:" line every 300 frames. The span of a buffer includes the time the GPU
 * gave to other processes while it ran. */
static int g_ts_on = -1;
static VkQueryPool g_ts_pool;
static double g_ts_ns;
static LONG64 g_ts_n;
/* Session 9: the same per FRAME (the frame a buffer was recorded for), with the time between two presents and whether the frame
 * was a battle frame (compute dispatches and more than 120 draws): median / p99 of the battle frames at exit ("nvn_vk_gpu_fight:"). */
#define FRSTAT_N 40000
static float g_fr_gpu[FRSTAT_N], g_fr_wall[FRSTAT_N];
static uint8_t g_fr_fight[FRSTAT_N];
static LONG64 g_cur_frame, g_battle_frames;
/* [Recomps#1] finding 145, TEST ONLY: WT_VK_CUTC_ALT=1: its pieces are off in every other 300-frame stretch (the ones whose
 * "frames X..X+300" lines have X / 300 odd), to compare on and off with the same load on the PC */
int nvn_vk_cutc_live(void) {
    static int alt = -1;
    if (alt < 0) alt = getenv("WT_VK_CUTC_ALT") && atoi(getenv("WT_VK_CUTC_ALT"));
    return !alt || ((g_cur_frame - 1) / 300) % 2 == 0;
}
/* Round 16 (P3 section 15), all test / switch code:
 * WT_VK_PASSTIME=1 (with WT_VK_GPUTIME=1): a timestamp at the start of every pass (and of every run of compute
 *   dispatches, and of the present blit); the time to the next mark of the same command buffer is that segment's GPU time.
 *   Summed per kind of pass over the frames with fighters: "nvn_vk_pass:" lines at exit.
 * WT_VK_SPLIT=<n>: the command buffer is given to the GPU at the first pass change after n draws instead of once per
 *   batch (the whole frame), so the GPU works on the frame's first passes while the render thread still records the rest.
 *   0 = one submission per batch as before.
 * "nvn_vk_timeline:" line (every 300 frames, frames with fighters): when, after the start of the batch replay, the first
 *   and the last submission of the frame were made, when the present job began, and the game's waits for a fence. */
#define PT_MAX 96
#define PT_KINDS 64
typedef struct { int w, h, ncol, cf, depth, win, what; } PtKind;      /* what: 0 pass, 1 compute dispatches, 2 present blit */
static int g_pt_on = -1, g_pt_nkind, g_split = -1;
static VkQueryPool g_pt_pool;
static PtKind g_pt_kind[PT_KINDS];
static double g_pt_ns[PT_KINDS];
static LONG64 g_pt_cnt[PT_KINDS], g_pt_draws[PT_KINDS], g_pt_frames, g_cmd_draws, g_splits;
static struct { int n, fight, last_what; uint8_t kind[PT_MAX]; LONG64 d0; } g_pt_slot[NSLOT];
/* Round 16, the owner's "something in our shaders": every frame with fighters in which a pipeline (a program pair in a
 * pass signature) is drawn for the FIRST time is counted with what that cost; WT_VK_FIRSTLOG=1 prints a line per such
 * frame ("nvn_vk_first:"); the sums are printed at exit in any case. linked = made at this draw by a link of ready stage
 * libraries; made = compiled at the draw or waited for; newsig = the pass signature (render-target formats) was new. */
static LONG64 g_fu_fr_n, g_fu_fr_linked, g_fu_fr_made, g_fu_fr_tk, g_fu_fr_newsig;
static LONG64 g_fu_frames, g_fu_total, g_fu_linked, g_fu_made, g_fu_newsig, g_fu_tk, g_fu_slow, g_fu_fight_frames, g_fu_fight_slow, g_fu_slow_tex;
#define VK_SPLIT_DEFAULT 0
static LONG64 g_tl_t0, g_tl_first, g_tl_last, g_tl_sum[8], g_tl_n;      /* sums: 0 first submission, 1 last submission, 2 present job, 3 fence waits (count), 4 fence wait ticks, 5 end of a fence wait after the batch start */
void nvn_front_done_moved(void);                   /* nvn_gl.c (finding 138): R.done moved, a game thread may wait for it */
static void slot_wait(Slot *s) {
    if (!s->pending) return;
    for (int i = 0; i < NSLOT; i++) if (R.slot[i].pending && R.slot[i].serial < s->serial) slot_wait(&R.slot[i]);   /* [Recomps#1] in submission order (oq_land) */
    LONG64 t0 = tk();
    VkResult r = vkWaitForFences(V.device, 1, &s->fence, VK_TRUE, 20000000000ull);
    g_tm[0] += tk() - t0;
    if (r != VK_SUCCESS) { if (r == VK_ERROR_DEVICE_LOST) fault_dump(); ckpt_dump(); vkd_fail(r == VK_TIMEOUT ? "a submitted command buffer did not finish within 20 s (%s): the GPU is stuck" : "the wait for a submitted command buffer ended with %s (no 20 s passed): the GPU hung or faulted and the driver or the system reset it", vk_result_name(r)); }      /* [issue 163] a lost device ends the wait at once: "within 20 s" was read as a 20 s wait */
    VKC(vkResetFences(V.device, 1, &s->fence));
    if (g_ts_on > 0) {                             /* WT_VK_GPUTIME=1: the GPU's own clock at the first and the last command of this buffer */
        uint64_t ts[2] = {0, 0};
        if (vkGetQueryPoolResults(V.device, g_ts_pool, (uint32_t)(s - R.slot) * 2, 2, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && ts[1] >= ts[0]) { double ns = (double)(ts[1] - ts[0]) * (double)V.props.limits.timestampPeriod; g_ts_ns += ns; g_ts_n++; if (s->ts_frame >= 0 && s->ts_frame < FRSTAT_N) g_fr_gpu[s->ts_frame] += (float)(ns / 1e6); }
        int si = (int)(s - R.slot);
        if (g_pt_on > 0 && g_pt_slot[si].n) {      /* WT_VK_PASSTIME: the segments of this command buffer */
            static uint64_t pt[PT_MAX];
            int n = g_pt_slot[si].n;
            if (ts[1] && vkGetQueryPoolResults(V.device, g_pt_pool, (uint32_t)si * PT_MAX, (uint32_t)n, sizeof pt[0] * (size_t)n, pt, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && g_pt_slot[si].fight)
                for (int i = 0; i < n; i++) {
                    uint64_t end = i + 1 < n ? pt[i + 1] : ts[1];
                    if (end >= pt[i]) { g_pt_ns[g_pt_slot[si].kind[i]] += (double)(end - pt[i]) * (double)V.props.limits.timestampPeriod; g_pt_cnt[g_pt_slot[si].kind[i]]++; }
                }
            g_pt_slot[si].n = 0;
        }
    }
    oq_land((int)(s - R.slot));                    /* [Recomps#1] counter reports of this command buffer */
    lr_land((int)(s - R.slot));                    /* [Recomps#1] finding 118: texels the game reads on the CPU */
    s->pending = 0;
    if (s->serial > R.done) { R.done = s->serial; nvn_front_done_moved(); }      /* finding 138: a game thread waiting for this fence goes on */
}
static void garbage_collect(void);
static uint32_t g_tset_gen = 1;                   /* texture descriptor sets live as long as the command buffer whose pools they come from */
static int g_tset_used, g_tset_list_used;
/* [Recomps#1] finding 93: the dynamic state last recorded into the current command buffer. The game binds its state objects
 * (depth-stencil, blend, polygon ...) before most draws even when they do not change, and every bind re-sent the whole
 * dynamic state (about 30 commands). A value now goes into the command buffer only when it differs from what the command
 * buffer already holds. Every pipeline of the draws declares the same dynamic states (pipe_dyn_list), so a pipeline bind
 * keeps them; the shadow is forgotten where a command buffer begins and where our own stencil clear sets state of its own.
 * WT_VK_DYNSHADOW=0: everything sent at every change as before. */
typedef struct { VkViewport vp; VkRect2D sc; float lw, bias[3], blendc[4]; uint32_t scm[2], swm[2], sref[2], cull, ff, dte, dwe, dop, ste, sop[2][4], dbe, rd, dbt; float dbr[2]; } DynSh;
typedef struct { VkBool32 en[8]; VkColorBlendEquationEXT eq[8]; VkColorComponentFlags wm[8]; uint32_t poly, a2c, smask, samples, dclamp; } DynSh3;
static DynSh g_dsh;
static DynSh3 g_dsh3;
static int g_dsh_ok, g_dsh3_ok, g_dsh_topo = -1, g_dsh_rst = -1, g_dsh_on = -1;
static LONG64 g_dsh_sent, g_dsh_kept;              /* state commands recorded / left out (printed with nvn_vk_perf) */
static void dsh_forget(void) { g_dsh_ok = g_dsh3_ok = 0; g_dsh_topo = g_dsh_rst = -1; }
static int dsh_on(void) { if (g_dsh_on < 0) g_dsh_on = !(getenv("WT_VK_DYNSHADOW") && !atoi(getenv("WT_VK_DYNSHADOW"))); return g_dsh_on; }
static int g_cb_lazy_bar;                        /* [witchtime] cb_defer_pending: the next command buffer starts with a full barrier */
static uint64_t g_gpu_writes, g_gpu_writes_cmd;    /* [witchtime] g_gpu_writes (below) when the command buffer being recorded began */
static int g_gce_n; static void gce_flush(void);   /* [witchtime] counts of indirect draws the GPU applies without drawIndirectCount (gce_add, below) */
static void cmd_begin(void) {
    if (R.recording) return;
    g_gpu_writes_cmd = g_gpu_writes;
    dsh_forget();
    g_tset_gen++; g_tset_used = 0; g_tset_list_used = 0;
    R.cur = (R.cur + 1) % NSLOT;
    Slot *s = &R.slot[R.cur];
    slot_wait(s);
    for (int i = 0; i < s->npool; i++) VKC(vkResetDescriptorPool(V.device, s->pool[i], 0));
    s->ipool = 0;
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VKC(vkResetCommandBuffer(s->cmd, 0));
    VKC(vkBeginCommandBuffer(s->cmd, &bi));
    R.cmd = s->cmd; R.recording = 1; R.in_pass = 0; R.pipe_bound = NULL; R.dyn_dirty = R.vi_dirty = 1;
    if (g_cb_lazy_bar) {                           /* [witchtime] issues 132, 133: the last batch may still run on the GPU (cb_defer_pending): its reads and writes come before this batch's */
        VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        vkCmdPipelineBarrier(R.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        g_cb_lazy_bar = 0;
    }
    oq_slot_reset(R.cur);                                 /* [Recomps#1] occlusion queries of this slot */
    if (g_ts_on < 0) {
        g_ts_on = getenv("WT_VK_GPUTIME") && atoi(getenv("WT_VK_GPUTIME")) && V.props.limits.timestampComputeAndGraphics;
        if (g_ts_on) { VkQueryPoolCreateInfo qi = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; qi.queryType = VK_QUERY_TYPE_TIMESTAMP; qi.queryCount = NSLOT * 2; VKC(vkCreateQueryPool(V.device, &qi, NULL, &g_ts_pool)); }
    }
    s->ts_frame = g_cur_frame;
    if (g_ts_on > 0) { vkCmdResetQueryPool(s->cmd, g_ts_pool, (uint32_t)R.cur * 2, 2); vkCmdWriteTimestamp(s->cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_ts_pool, (uint32_t)R.cur * 2); }
    if (g_pt_on < 0) {
        g_pt_on = g_ts_on > 0 && getenv("WT_VK_PASSTIME") && atoi(getenv("WT_VK_PASSTIME"));
        if (g_pt_on) { VkQueryPoolCreateInfo qi = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; qi.queryType = VK_QUERY_TYPE_TIMESTAMP; qi.queryCount = NSLOT * PT_MAX; VKC(vkCreateQueryPool(V.device, &qi, NULL, &g_pt_pool)); }
    }
    if (g_pt_on > 0) { vkCmdResetQueryPool(s->cmd, g_pt_pool, (uint32_t)R.cur * PT_MAX, PT_MAX); g_pt_slot[R.cur].n = 0; g_pt_slot[R.cur].last_what = -1; }
    g_cmd_draws = 0;
    garbage_collect();
}
static volatile LONG g_in_fight;
/* WT_VK_PASSTIME: a mark in the command buffer being recorded (see the comment at PT_MAX). */
static void pt_mark(int w, int h, int ncol, int cf, int depth, int win, int what) {
    if (g_pt_on <= 0 || !R.recording) return;
    int si = R.cur, k;
    if (g_pt_slot[si].n) g_pt_draws[g_pt_slot[si].kind[g_pt_slot[si].n - 1]] += g_cmd_draws - g_pt_slot[si].d0;
    g_pt_slot[si].d0 = g_cmd_draws;
    if (g_pt_slot[si].n == PT_MAX) return;
    for (k = 0; k < g_pt_nkind; k++) { PtKind *q = &g_pt_kind[k]; if (q->w == w && q->h == h && q->ncol == ncol && q->cf == cf && q->depth == depth && q->win == win && q->what == what) break; }
    if (k == g_pt_nkind) { if (k == PT_KINDS) k = PT_KINDS - 1; else { PtKind q = {w, h, ncol, cf, depth, win, what}; g_pt_kind[k] = q; g_pt_nkind++; } }
    vkCmdWriteTimestamp(R.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_pt_pool, (uint32_t)(si * PT_MAX + g_pt_slot[si].n));
    g_pt_slot[si].kind[g_pt_slot[si].n++] = (uint8_t)k; g_pt_slot[si].fight = g_in_fight; g_pt_slot[si].last_what = what;
}
/* Ends the command buffer being recorded and gives it to the queue. Returns its number (the last one when nothing was recorded). */
static uint64_t cmd_submit(VkSemaphore wait, VkSemaphore signal) {
    if (!R.recording) { if (!wait && !signal) return R.serial; cmd_begin(); }
    pass_end();
    Slot *s = &R.slot[R.cur];
    if (g_ts_on > 0) vkCmdWriteTimestamp(s->cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_ts_pool, (uint32_t)R.cur * 2 + 1);
    if (g_pt_on > 0 && g_pt_slot[R.cur].n) g_pt_draws[g_pt_slot[R.cur].kind[g_pt_slot[R.cur].n - 1]] += g_cmd_draws - g_pt_slot[R.cur].d0;
    if (g_tl_t0) { LONG64 now = tk(); if (!g_tl_first) g_tl_first = now; g_tl_last = now; }
    VKC(vkEndCommandBuffer(s->cmd));
    if (g_gce_n) gce_flush();
    VkCommandBuffer cbs[2];
    uint32_t ncb = 0;
    if (s->up_rec) {                               /* [Recomps#1] finding 140: the copies into vertex buffers kept on the GPU, before the draws that read them */
        VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; mb.dstAccessMask = s->up_ovl ? VK_ACCESS_MEMORY_READ_BIT : VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
        vkCmdPipelineBarrier(s->up, VK_PIPELINE_STAGE_TRANSFER_BIT, s->up_ovl ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT : VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, 1, &mb, 0, NULL, 0, NULL);      /* up_ovl: GPU copies into the ring (gcp_patch), read by any stage */
        s->up_ovl = 0;
        VKC(vkEndCommandBuffer(s->up));
        cbs[ncb++] = s->up; s->up_rec = 0;
    }
    cbs[ncb++] = s->cmd;
    VkFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo sb = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    if (wait) { sb.waitSemaphoreCount = 1; sb.pWaitSemaphores = &wait; sb.pWaitDstStageMask = &stage; }
    if (signal) { sb.signalSemaphoreCount = 1; sb.pSignalSemaphores = &signal; }
    sb.commandBufferCount = ncb; sb.pCommandBuffers = cbs;
    VKC(vkQueueSubmit(V.queue, 1, &sb, s->fence));
    s->pending = 1; s->serial = ++R.serial;
    R.recording = 0; R.cmd = NULL; R.flushes++;
    return R.serial;
}
static void gcp_settle_done(void);
static void cmd_wait_all(void) { cmd_submit(NULL, NULL); for (int i = 0; i < NSLOT; i++) slot_wait(&R.slot[i]); R.done = R.serial; gcp_settle_done(); nvn_front_done_moved(); }

/* ---------------------------------------------------------------- stream ring */
#define RING_ALIGN 256
static void cb_ring_wrap(void);
static uint64_t ring_raw(const void *p, uint64_t n) {
    R.ring_pos = (R.ring_pos + RING_ALIGN - 1) & ~(uint64_t)(RING_ALIGN - 1);
    if (n > R.ring_size / 4) vkd_fail("a range of %llu bytes does not fit the stream ring (%llu MB)", (unsigned long long)n, (unsigned long long)(R.ring_size >> 20));
    if (R.ring_pos + n > R.ring_size) { cmd_wait_all(); cb_ring_wrap(); R.ring_pos = 0; R.gen++; R.ring_wraps++; }     /* everything that reads the ring has finished */
    uint64_t off = R.ring_pos;
    if (p) memcpy((uint8_t *)R.ring_mem.map + off, p, (size_t)n);
    R.ring_pos += n;
    return off;
}
static LONG64 g_rp_asked, g_rp_hits, g_rp_bytes;     /* finding 138: the range cache of ring_put ("nvn_vk_ring:" line) */
static int g_ngcp;                                 /* [witchtime] issues 132, 133: GPU buffer copies not in guest memory yet (gcp_add) */
static void gcp_patch(uint64_t addr, uint64_t size, uint64_t off);
static uint64_t ring_put(uint64_t addr, uint64_t size) {
    unsigned h = (unsigned)(((addr >> 4) ^ (size * 0x9E3779B1u)) * 2654435761u) >> 19;
    g_rp_asked++;
    for (int probe = 0; probe < 8; probe++) {
        unsigned i = (h + (unsigned)probe) & 8191;
        if (R.acache[i].gen == R.gen && R.acache[i].addr == addr && R.acache[i].size == size) { g_rp_hits++; return R.acache[i].off; }
        if (R.acache[i].gen != R.gen) { h = i; break; }
    }
    uint64_t off = ring_raw(P(addr), size);
    if (g_ngcp) gcp_patch(addr, size, off);
    g_rp_bytes += (LONG64)size;
    h &= 8191;
    R.acache[h].addr = addr; R.acache[h].size = size; R.acache[h].off = off; R.acache[h].gen = R.gen;
    return off;
}
