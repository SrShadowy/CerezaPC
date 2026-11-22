/*
 * CerezaPC NVN OpenGL Backend — NVN Debug Labels, Sync & Builders
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */



/* ================================================================ the rest of the NVN API (plan\phases\G1_nvn_audit.md)
 * Signatures and enum values: the public nvn.h (open-ead/nnheaders, MIT). Every entry point the game obtains has a handler
 * here or in nvn_stub.c; the ones that have no effect on this platform by the API's own meaning say why in nvn_audit_notes.tsv. */

/* ---- debug labels: kept for every object (nvn_label_get), and given to the OpenGL object where there is one */
typedef struct LabelEnt { uint64_t key; char text[96]; struct LabelEnt *next; } LabelEnt;
static LabelEnt *g_labels[1024];
static SRWLOCK g_label_lock = SRWLOCK_INIT;
void nvn_label_set(uint64_t obj, const char *text) {
    unsigned h = (unsigned)((obj >> 4) * 2654435761u) & 1023;
    AcquireSRWLockExclusive(&g_label_lock);
    LabelEnt *e = g_labels[h];
    while (e && e->key != obj) e = e->next;
    if (!e) { e = calloc(1, sizeof *e); e->key = obj; e->next = g_labels[h]; g_labels[h] = e; }
    snprintf(e->text, sizeof e->text, "%s", text ? text : "");
    ReleaseSRWLockExclusive(&g_label_lock);
}
const char *nvn_label_get(uint64_t obj) {
    unsigned h = (unsigned)((obj >> 4) * 2654435761u) & 1023;
    const char *r = "";
    AcquireSRWLockShared(&g_label_lock);
    for (LabelEnt *e = g_labels[h]; e; e = e->next) if (e->key == obj) r = e->text;
    ReleaseSRWLockShared(&g_label_lock);
    return r;
}
void nvn_label_drop(uint64_t obj) { if (nvn_label_get(obj)[0]) nvn_label_set(obj, ""); }
static void any_set_label(Ctx *c) {                     /* nvn<Object>SetDebugLabel(object, const char *label) */
    nvn_label_set(A0, A1 ? (const char *)P(A1) : "");
    Tex *t = hobj(A0, K_TEX);
    Prog *p = hobj(A0, K_PROG);
    if (t) t->label_dirty = 1;                          /* applied by tex_sync on the render thread */
    if (p) p->label_dirty = 1;                          /* applied when its GLSL programs are next used */
}
static void any_debug_id(Ctx *c) { RET(A0); }           /* nvn<Object>GetDebugID: a number unique to the object: its address */

/* ---- device */
static uint64_t g_nvn_device;
static int g_device_flags;
static LARGE_INTEGER g_qpf;
static uint64_t now_ns(void) {
    LARGE_INTEGER t;
    if (!g_qpf.QuadPart) QueryPerformanceFrequency(&g_qpf);
    QueryPerformanceCounter(&t);
    return (uint64_t)(t.QuadPart / g_qpf.QuadPart) * 1000000000ull + (uint64_t)(t.QuadPart % g_qpf.QuadPart) * 1000000000ull / (uint64_t)g_qpf.QuadPart;
}
static void devb_defaults(Ctx *c) { memset(P(A0), 0, 0x40); }
static void devb_set_flags(Ctx *c) { wr32(A0, (uint32_t)A1); }
static void devb_get_flags(Ctx *c) { RET(rd32(A0)); }
static void dev_initialize(Ctx *c) { g_nvn_device = A0; g_device_flags = A1 ? (int)rd32(A1) : 0; RET(1); }      /* (device, builder) */
static void dev_finalize(Ctx *c) { if (g_nvn_device == A0) g_nvn_device = 0; }
static void dev_get_origin_mode(Ctx *c) { RET(g_origin_mode); }
static void dev_get_depth_mode(Ctx *c) { RET(g_depth_mode); }
static void dev_timestamp_now(Ctx *c) { RET(now_ns()); }
static void dev_timestamp_of(Ctx *c) { RET(A1 ? rd64(A1 + 8) : 0); }      /* (device, const NVNcounterData *): counter timestamps are written in nanoseconds */
static void dev_debug_domain(Ctx *c) { static volatile LONG next; RET(InterlockedIncrement(&next)); }
static void dev_separate_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)(uint32_t)A1 | 0x100000000ull); }   /* nvnDeviceGetSeparateTextureHandle [sdk 0x41bc60] */
static void dev_separate_sampler_handle(Ctx *c) { RET((uint64_t)((int64_t)(int32_t)(uint32_t)A1 << 20)); }                 /* nvnDeviceGetSeparateSamplerHandle [sdk 0x41bc50]: sbfiz x0, x1, #20, #32 */
static void dev_debugger_attached(Ctx *c) { RET(0); }   /* no external NVN debugger exists for this process: the true answer */
/* nvnDeviceInstallDebugCallback: in this SDK build the function is a bare `ret` [sdk 0x41b890] (the entry the name resolves to in
 * the table nvnDeviceGetProcAddress reads, [0x41d6a0] -> table [0xc28398]): nothing is stored, nothing can ever be reported.
 * Bound to n_nop in the table below. */
static void job_housekeeping(void *arg) { (void)arg; gl_housekeeping(); }
static void dev_apply_deferred(Ctx *c) { gl_run(g_rb->housekeeping, NULL); }      /* (device, age): objects finalized so far are released now */
static void any_get_device(Ctx *c) { RET(g_nvn_device); }                       /* nvn<Builder>GetDevice: there is one device */
static void any_set_device(Ctx *c) { if (A1) g_nvn_device = A1; }               /* nvn<Builder>SetDevice(builder, device) */

/* ---- sync objects: OpenGL fences */
static void sync_initialize(Ctx *c) { hnew(A0, K_SYNC, sizeof(SyncObj)); RET(1); }
static void job_sync_drop(void *arg) { SyncObj *o = arg; if (o->s) glDeleteSync(o->s); o->s = NULL; }
static void sync_finalize(Ctx *c) {                     /* the small host record stays: a recorded FenceSync / WaitSync may still name it */
    SyncObj *o = hobj(A0, K_SYNC);
    if (!o) return;
    InterlockedExchange(&o->dead, 1);
    wr32(A0 + 8, 0);
    gl_run(g_rb->sync_drop, o);
}
static void fence_now(SyncObj *o, int flags) {
    if (o->dead) return;
    if (o->s) glDeleteSync(o->s);
    o->s = glFenceSync(0x9117 /* SYNC_GPU_COMMANDS_COMPLETE */, 0);
    if (flags & 1) glFlush();                           /* NVN_SYNC_FLAG_FLUSH_FOR_CPU */
}
static void job_fence(void *arg) { SyncJob *j = arg; fence_now(j->o, j->flags); }
static void queue_fence_sync(Ctx *c) {                  /* (queue, sync, condition, flags) */
    L1T("fence sync %llx", (unsigned long long)A1);
    SyncObj *o = hobj(A1, K_SYNC);
    SyncJob j = {o, (int)A3, 0, 0};
    if (o) { InterlockedIncrement(&o->posted); if (gl_async_on()) gl_post(g_rb->fence, &j, sizeof j); else gl_run(g_rb->fence, &j); }      /* posted: finding 138 */
}
/* [Recomps#1] finding 138 ("the game's waits"): a SyncWait or QueueWaitSync is a job, and a job runs after every job
 * posted before it. B2's main thread begins each frame with a SyncWait on the window texture's acquire sync (never fenced:
 * its job answers 3 at once), right after it has posted the last frame's submission, present and fence: in a heavy fight
 * frame at 120 fps it stood there 4-5 ms, the whole replay of that submission, before it could run the next frame's logic
 * (3-4 ms): the game and the replay took turns (9-10 ms frames). Now answered on the game's thread (Vulkan; WT_FASTSYNC=0:
 * every wait is a job as before):
 *   - SyncWait on the window texture's sync that no fence ever named (posted 0): 3 at once, the job's answer; the pipe /
 *     refresh handling below as before;
 *   - SyncWait on a sync whose every fence the game issued has run (posted == ran) and whose submission, with all before
 *     it, has finished and landed (nvn_vk_sync_done: its read-backs are in guest memory): 0, signalled already, the job's
 *     answer when it finds the same (B2's main thread waits next on the frame fence it issued two frames before);
 *   - QueueWaitSync (on the console the queue waits, not the CPU): never fenced: 0 at once (the job waits for nothing and
 *     answers 0); fenced, run, finished and landed: 1 at once. B2's render thread calls it once a frame on the next window
 *     texture's acquire sync, never fenced; behind the replay it would have been the next wait.
 *   - a fence not finished yet: waited for on the game's thread (sync_wait_here, below).
 * Anything else (a list submitted twice: unsafe; a sync finalized; never fenced and not the window's) is a job as before.
 * Counted in the "nvn_jobwait:" line (answered at once, waited for here, and why the others took a job). */
static int g_fastsync = -1;
static volatile LONG64 g_fs[11];     /* answered without a job: 0 SyncWait window, 1 SyncWait done, 2 QueueWaitSync never fenced, 3 QueueWaitSync done; jobs: 4 SyncWait on a fence not run yet, 5 run, not finished, 6 never fenced (not the window) / unsafe / finalized, 7 QueueWaitSync; 8 SyncWait waited for on the game's thread (sync_wait_here), 9 its ticks; 10 job: run, not finished, a timeout under 1 s */
static int fastsync_on(void) { if (g_fastsync < 0) g_fastsync = !strcmp(g_rb->name, "vk") && !(getenv("WT_FASTSYNC") && !atoi(getenv("WT_FASTSYNC"))); return g_fastsync; }
int nvn_vk_sync_done(const SyncObj *o);                 /* nvn_vk_draw.c */
static int sync_fast_done(const SyncObj *o) { return !o->dead && !o->unsafe && o->posted && o->posted == o->ran && nvn_vk_sync_done(o); }      /* ran is read before s (nvn_vk_draw.c sync_ran) */
/* A fence not finished yet. B2 waits on the fence it issued two frames before, and after a long frame its frame limiter
 * lets it run frames back to back until it is on time again: then that fence has run but its submission is still on the
 * GPU, or (the render thread over a frame behind) its job has not even run; its SyncWait job then waited behind one or two
 * more replays (4.6-21 ms, the slow-wait job log) after the fence had run and finished. Now the game's thread waits for the
 * fence to run (ran) and finish (R.done, kept current by the render thread during a replay, slot_poll, and between jobs),
 * woken by the render thread (nvn_front_done_moved). The job as before once every job posted before this call has run
 * (the job would have begun then: never later than before; e.g. a fence in a command list not submitted yet, or compute
 * copy-backs to land, nvn_vk_sync_done), when the render thread has nothing to run (nobody would see the GPU finish: the
 * job then runs at once and waits for the fence), or for a timeout under a second. 1 = finished (CONDITION_SATISFIED). */
static SRWLOCK g_dw_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE g_dw_cv = CONDITION_VARIABLE_INIT;
static volatile LONG g_dw_waiters;
void nvn_front_done_moved(void) {                       /* render thread: R.done or a sync's ran moved, or it is idle */
    MemoryBarrier();                                    /* that store before g_dw_waiters (a waiter counts itself, then looks) */
    if (!g_dw_waiters) return;
    AcquireSRWLockExclusive(&g_dw_lock); ReleaseSRWLockExclusive(&g_dw_lock);      /* a waiter is asleep or has not looked yet */
    WakeAllConditionVariable(&g_dw_cv);
}
static int sync_wait_here(SyncObj *o, uint64_t timeout_ns) {
    if (timeout_ns < 1000000000ull || o->dead || o->unsafe || !o->posted || o->ran > o->posted) return 0;
    LONG64 before = g_job_posted_n;                     /* the jobs posted before this call (render_loop counts the ones run) */
    int done = 0;
    InterlockedIncrement(&g_dw_waiters);
    AcquireSRWLockExclusive(&g_dw_lock);
    for (;;) {
        if (sync_fast_done(o)) { done = 1; break; }
        if (o->dead || o->unsafe || o->ran > o->posted) break;
        if (g_job_ran_n >= before) break;          /* every job posted before this call has run: the job, which would have begun now */
        if (!*(Job *volatile *)&g_job_head && !g_rt_cur) break;      /* the render thread is idle (the head first: render_loop sets g_rt_cur as it takes the head) */
        SleepConditionVariableSRW(&g_dw_cv, &g_dw_lock, 1, 0);
    }
    ReleaseSRWLockExclusive(&g_dw_lock);
    InterlockedDecrement(&g_dw_waiters);
    return done;
}
static void job_sync_wait(void *arg) {
    SyncJob *j = arg;
    if (!j->o->s) { j->result = 3; return; }            /* never fenced: NVN_SYNC_WAIT_RESULT_FAILED */
    GLenum r = glClientWaitSync(j->o->s, 1 /* SYNC_FLUSH_COMMANDS_BIT */, j->timeout);
    j->result = r == 0x911A ? 0 : r == 0x911C ? 1 : r == 0x911B ? 2 : 3;       /* already signaled, condition satisfied, timeout expired, failed */
}
static void sync_wait(Ctx *c) {                         /* (sync, timeoutNs) -> NVNsyncWaitResult */
    L1T("sync wait %llx%s", (unsigned long long)A0, hobj(A0, K_SYNC) == g_window_sync ? " (WINDOW texture)" : "");
    SyncObj *o = hobj(A0, K_SYNC);
    SyncJob j = {o, 0, A1, 3};
    LONG64 sw0 = 0;
    if (o && fastsync_on() && o == g_window_sync && !o->posted) { j.result = 3; InterlockedIncrement64(&g_fs[0]); }      /* finding 138: see fastsync_on */
    else if (o && fastsync_on() && o != g_window_sync && sync_fast_done(o)) { j.result = 0; InterlockedIncrement64(&g_fs[1]); }
    else if (o && fastsync_on() && o != g_window_sync && (sw0 = pf_now(), sync_wait_here(o, A1))) { j.result = 1; InterlockedIncrement64(&g_fs[8]); InterlockedExchangeAdd64(&g_fs[9], pf_now() - sw0); }
    else if (o) {
        if (fastsync_on() && o != g_window_sync) InterlockedIncrement64(&g_fs[o->dead || o->unsafe || !o->posted ? 6 : o->posted != o->ran ? 4 : A1 < 1000000000ull ? 10 : 5]);
        gl_run(g_rb->sync_wait, &j);
        if (GetCurrentThreadId() != g_render_tid) jw_add(o == g_window_sync ? 0 : 1 + (j.result & 3), t_jw);      /* finding 138 */
    }
    if (o && o == g_window_sync && A1 && j.result == 3) {      /* P3 round 3: the window texture's sync (never fenced by us): it is free at the refresh that shows the queued frame (display.c) */
        if (l1_pipe_wait()) j.result = 1; else {      /* L1 round 2: pipe mode does not hold here */
        l1_early_present();                                    /* L1 (latency = early / WT_L1_EARLY=1): the picture the game finished before this wait goes to the window now (at its tick) */
        if (display_wait_refresh()) j.result = 1;             /* NVN_SYNC_WAIT_RESULT_CONDITION_SATISFIED; otherwise as before */
        }
    }
    RET(j.result);
}
static void job_server_wait(void *arg) { SyncJob *j = arg; if (j->o->s) glWaitSync(j->o->s, 0, 0xFFFFFFFFFFFFFFFFull); j->result = j->o->s != NULL; }
static void queue_wait_sync(Ctx *c) {                   /* (queue, sync) -> NVNboolean */
    SyncObj *o = hobj(A1, K_SYNC);
    SyncJob j = {o, 0, 0, 0};
    if (o && fastsync_on() && !o->posted && !o->s) InterlockedIncrement64(&g_fs[2]);      /* finding 138: never fenced: the job waits for nothing and answers 0 */
    else if (o && fastsync_on() && sync_fast_done(o)) { j.result = 1; InterlockedIncrement64(&g_fs[3]); }      /* the job's answer for a finished fence */
    else if (o) { if (fastsync_on()) InterlockedIncrement64(&g_fs[7]); gl_run(g_rb->server_wait, &j); }
    RET(j.result);
}
static void sync_no_gl_interop(Ctx *c) { RET(0); }

/* ---- events: a 32-bit value in memory pool storage that the CPU and queued commands signal and wait for.
 * NVNeventBuilder: +0 pool, +8 offset. NVNevent: +0 pool, +8 offset, +16 address of the value. */
static void evb_defaults(Ctx *c) { memset(P(A0), 0, 0x20); }
static void evb_storage(Ctx *c) { wr64(A0, A1); wr64(A0 + 8, A2); }
static void evb_get_storage(Ctx *c) { if (A1) wr64(A1, rd64(A0 + 8)); RET(rd64(A0)); }
static void ev_get_pool(Ctx *c) { RET(rd64(A0)); }
static void ev_get_offset(Ctx *c) { RET(rd64(A0 + 8)); }
static void ev_initialize(Ctx *c) {                     /* (event, builder) */
    uint64_t mem = 0, size = 0, pool = rd64(A1), off = rd64(A1 + 8);
    memset(P(A0), 0, 0x40);
    wr64(A0, pool); wr64(A0 + 8, off);
    if (!pool || !nvn_pool_range(pool, &mem, &size) || !mem || off + 4 > size) { RET(0); return; }
    wr64(A0 + 16, mem + off);
    RET(1);
}
static void ev_finalize(Ctx *c) { wr64(A0 + 16, 0); }
static void ev_get_value(Ctx *c) { uint64_t a = rd64(A0 + 16); RET(a ? rd32(a) : 0); }
static void event_signal_at(uint64_t a, int mode, uint32_t value) {
    if (!a) return;
    if (mode == 1) InterlockedExchangeAdd((volatile LONG *)P(a), (LONG)value); else InterlockedExchange((volatile LONG *)P(a), (LONG)value);
}
static void ev_signal(Ctx *c) { event_signal_at(rd64(A0 + 16), (int)A1, (uint32_t)A2); }      /* (event, mode, value) */

/* ---- queue. NVNqueueBuilder (0x40): +0 queue memory, +8 its size, +0x10 command, +0x18 compute, +0x20 control memory size,
 * +0x28 command flush threshold, +0x30 flags, +0x34 priority. NVNqueue: +0 host record. */
static void qb_defaults(Ctx *c) {                       /* sizes: the defaults of the device (nvnDeviceGetInteger 0x3a / 0x3d / 0x3b in this table), priority normal */
    memset(P(A0), 0, 0x40);
    wr64(A0 + 0x10, 65536); wr64(A0 + 0x18, 262144); wr64(A0 + 0x20, 16384); wr64(A0 + 0x28, 0); wr32(A0 + 0x34, 100);
}
static void qb_set_flags(Ctx *c) { wr32(A0 + 0x30, (uint32_t)A1); }
static void qb_set_cmd(Ctx *c) { wr64(A0 + 0x10, A1); }
static void qb_set_compute(Ctx *c) { wr64(A0 + 0x18, A1); }
static void qb_set_control(Ctx *c) { wr64(A0 + 0x20, A1); }
static void qb_set_threshold(Ctx *c) { wr64(A0 + 0x28, A1); }
static void qb_set_priority(Ctx *c) { wr32(A0 + 0x34, (uint32_t)A1); }
static void qb_set_memory(Ctx *c) { wr64(A0, A1); wr64(A0 + 8, A2); }
static void qb_get_flags(Ctx *c) { RET(rd32(A0 + 0x30)); }
static void qb_get_cmd(Ctx *c) { RET(rd64(A0 + 0x10)); }
static void qb_get_compute(Ctx *c) { RET(rd64(A0 + 0x18)); }
static void qb_get_control(Ctx *c) { RET(rd64(A0 + 0x20)); }
static void qb_get_threshold(Ctx *c) { RET(rd64(A0 + 0x28)); }
static void qb_get_priority(Ctx *c) { RET(rd32(A0 + 0x34)); }
static void qb_get_memory(Ctx *c) { RET(rd64(A0)); }
static void qb_get_memory_size(Ctx *c) { RET(rd64(A0 + 8)); }
static void qb_get_queue_memory_size(Ctx *c) { RET((rd64(A0 + 0x10) + rd64(A0 + 0x18) + rd64(A0 + 0x20) + 0xfff) & ~0xfffull); }   /* what a queue with these sizes needs */
static void queue_initialize(Ctx *c) {                  /* (queue, builder) */
    QueueObj *q = hnew(A0, K_QUEUE, sizeof *q);
    q->cmd_size = rd64(A1 + 0x10); q->compute_size = rd64(A1 + 0x18); q->control_size = rd64(A1 + 0x20); q->flush_threshold = rd64(A1 + 0x28);
    q->flags = (int)rd32(A1 + 0x30); q->priority = (int)rd32(A1 + 0x34);
    RET(1);
}
static void queue_finalize(Ctx *c) { gl_barrier(); QueueObj *q = hobj(A0, K_QUEUE); if (q) { wr32(A0 + 8, 0); free(q); } nvn_label_drop(A0); }
static void queue_total_cmd(Ctx *c) { QueueObj *q = hobj(A0, K_QUEUE); RET(q ? q->cmd_used : 0); }
static void queue_total_control(Ctx *c) { QueueObj *q = hobj(A0, K_QUEUE); RET(q ? q->control_used : 0); }
static void queue_total_compute(Ctx *c) { QueueObj *q = hobj(A0, K_QUEUE); RET(q ? q->compute_used : 0); }
static void queue_reset_usage(Ctx *c) { QueueObj *q = hobj(A0, K_QUEUE); if (q) q->cmd_used = q->control_used = q->compute_used = 0; }
static void job_flush(void *arg) { (void)arg; glFlush(); }
static void job_finish(void *arg) { (void)arg; glFinish(); }
static void queue_flush(Ctx *c) { (void)c; if (gl_async_on()) gl_post(g_rb->flush, NULL, 0); else gl_run(g_rb->flush, NULL); }
static void queue_finish(Ctx *c) { (void)c; gl_run(g_rb->finish, NULL); }
static void job_reset_status(void *arg) { *(int *)arg = glGetGraphicsResetStatus ? (int)glGetGraphicsResetStatus() : 0; }
static void queue_get_error(Ctx *c) {                   /* (queue, NVNqueueErrorInfo *) -> NVNqueueGetErrorResult: the state of the real GPU context */
    int st = 0;
    gl_run(g_rb->reset_status, &st);
    RET(st ? 1 : 0);                                    /* GPU_NO_ERROR, or GPU_ERROR_UNKNOWN after a context reset */
}

/* ---- multisample state (0x18 bytes): +0 multisample enable, +1 alpha to coverage, +2 its dither, +3 bit 0 coverage to colour,
 * bit 1 sample locations, bit 2 sample location grid, bits 3..4 coverage modulation mode, bits 5..7 coverage-to-colour output;
 * +4 samples, +5 raster samples; +8..+23 sixteen sample locations, x in the low and y in the high four bits (sixteenths). */
static void ms_defaults(Ctx *c) { memset(P(A0), 0, 0x18); wr8(A0, 1); wr8(A0 + 2, 1); memset(P(A0 + 8), 0x88, 16); }
static void ms_enable(Ctx *c) { wr8(A0, (uint8_t)(A1 & 1)); }
static void ms_a2c(Ctx *c) { wr8(A0 + 1, (uint8_t)(A1 & 1)); }
static void ms_a2c_dither(Ctx *c) { wr8(A0 + 2, (uint8_t)(A1 & 1)); }
static void ms_samples(Ctx *c) { wr8(A0 + 4, (uint8_t)A1); }
static void ms_raster_samples(Ctx *c) { wr8(A0 + 5, (uint8_t)A1); }
static void ms_flag(uint64_t a, unsigned shift, unsigned mask, uint64_t v) { wr8(a + 3, (uint8_t)((rd8(a + 3) & ~(mask << shift)) | ((v & mask) << shift))); }
static void ms_c2c(Ctx *c) { ms_flag(A0, 0, 1, A1); }
static void ms_locations_on(Ctx *c) { ms_flag(A0, 1, 1, A1); }
static void ms_grid_on(Ctx *c) { ms_flag(A0, 2, 1, A1); }
static void ms_covmod(Ctx *c) { ms_flag(A0, 3, 3, A1); }
static void ms_c2c_output(Ctx *c) { ms_flag(A0, 5, 7, A1); }
static void ms_set_locations(Ctx *c) {                  /* (state, start, count, const float *xy pairs in [0, 1)) */
    for (int i = 0; i < (int)A2 && (int)A1 + i < 16; i++) {
        float x, y;
        memcpy(&x, P(A3 + (uint64_t)i * 8), 4); memcpy(&y, P(A3 + (uint64_t)i * 8 + 4), 4);
        int xi = (int)(x * 16.0f), yi = (int)(y * 16.0f);
        wr8(A0 + 8 + A1 + (uint64_t)i, (uint8_t)((xi < 0 ? 0 : xi > 15 ? 15 : xi) | (yi < 0 ? 0 : yi > 15 ? 15 : yi) << 4));
    }
}
static void ms_get_enable(Ctx *c) { RET(rd8(A0)); }
static void ms_get_a2c(Ctx *c) { RET(rd8(A0 + 1)); }
static void ms_get_a2c_dither(Ctx *c) { RET(rd8(A0 + 2)); }
static void ms_get_samples(Ctx *c) { RET(rd8(A0 + 4)); }
static void ms_get_raster_samples(Ctx *c) { RET(rd8(A0 + 5)); }
static void ms_get_c2c(Ctx *c) { RET(rd8(A0 + 3) & 1); }
static void ms_get_locations_on(Ctx *c) { RET((rd8(A0 + 3) >> 1) & 1); }
static void ms_get_grid_on(Ctx *c) { RET((rd8(A0 + 3) >> 2) & 1); }
static void ms_get_covmod(Ctx *c) { RET((rd8(A0 + 3) >> 3) & 3); }
static void ms_get_c2c_output(Ctx *c) { RET(rd8(A0 + 3) >> 5); }
static void job_grid(void *arg) { GLint *wh = arg; wh[0] = wh[1] = 1; glGetIntegerv(0x933E /* SAMPLE_LOCATION_PIXEL_GRID_WIDTH_NV */, &wh[0]); glGetIntegerv(0x933F, &wh[1]); while (glGetError()) {} }
static void ms_get_grid(Ctx *c) {                       /* (state, int *width, int *height): the grid this GPU repeats sample locations over */
    GLint wh[2] = {1, 1};
    if ((rd8(A0 + 3) >> 2) & 1) gl_run(g_rb->sample_grid, wh);
    if (A1) wr32(A1, (uint32_t)wh[0]);
    if (A2) wr32(A2, (uint32_t)wh[1]);
}

/* ---- the other small state objects: getters of what the setters stored */
/* blend state (8 bytes): +0 bits 0..2 target, 3..4 advanced overlap, 5 premultiplied source, 6 normalised destination;
 * +1..+4 functions, +5 +6 equations, +7 advanced mode */
static void blend_defaults(Ctx *c) { static const uint8_t d[8] = {0x20, 2, 1, 2, 1, 1, 1, 0}; memcpy(P(A0), d, 8); }
static void blend_target(Ctx *c) { wr8(A0, (uint8_t)((rd8(A0) & ~7) | (A1 & 7))); }
static void blend_adv_mode(Ctx *c) { wr8(A0 + 7, (uint8_t)A1); }
static void blend_adv_overlap(Ctx *c) { wr8(A0, (uint8_t)((rd8(A0) & ~0x18) | ((A1 & 3) << 3))); }
static void blend_adv_premult(Ctx *c) { wr8(A0, (uint8_t)((rd8(A0) & ~0x20) | ((A1 & 1) << 5))); }
static void blend_adv_normdst(Ctx *c) { wr8(A0, (uint8_t)((rd8(A0) & ~0x40) | ((A1 & 1) << 6))); }
static void blend_get_target(Ctx *c) { RET(rd8(A0) & 7); }
static void blend_get_func(Ctx *c) { for (int i = 0; i < 4; i++) if (c->x[1 + i]) wr32(c->x[1 + i], rd8(A0 + 1 + (uint64_t)i)); }
static void blend_get_equation(Ctx *c) { if (A1) wr32(A1, rd8(A0 + 5)); if (A2) wr32(A2, rd8(A0 + 6)); }
static void blend_get_adv_mode(Ctx *c) { RET(rd8(A0 + 7)); }
static void blend_get_adv_overlap(Ctx *c) { RET((rd8(A0) >> 3) & 3); }
static void blend_get_adv_premult(Ctx *c) { RET((rd8(A0) >> 5) & 1); }
static void blend_get_adv_normdst(Ctx *c) { RET((rd8(A0) >> 6) & 1); }
static void color_get_blend_enable(Ctx *c) { RET((rd8(A0) >> (A1 & 7)) & 1); }
static void color_get_logic_op(Ctx *c) { RET(rd8(A0 + 1)); }
static void color_get_alpha_test(Ctx *c) { RET(rd8(A0 + 2)); }
static void chanmask_get(Ctx *c) {                      /* (state, index, NVNboolean *r, *g, *b, *a) */
    uint32_t m = rd32(A0) >> (((uint32_t)A1 & 7) * 4);
    for (int i = 0; i < 4; i++) if (c->x[2 + i]) wr8(c->x[2 + i], (uint8_t)((m >> i) & 1));
}
static void ds_get_stencil_func(Ctx *c) { RET((rd64(A0) >> (A1 & 2 && !(A1 & 1) ? 12 : 8)) & 15); }       /* (state, face) */
static void ds_get_stencil_op(Ctx *c) {                 /* (state, face, *stencilFail, *depthFail, *depthPass) */
    uint64_t v = rd64(A0) >> (A1 & 2 && !(A1 & 1) ? 28 : 16);
    for (int i = 0; i < 3; i++) if (c->x[2 + i]) wr32(c->x[2 + i], (uint32_t)((v >> (i * 4)) & 15));
}
static void vattr_get_format(Ctx *c) { if (A1) wr32(A1, rd32(A0) & 0xff); if (A2) wr64(A2, rd32(A0) >> 14); }
static void vattr_get_stream(Ctx *c) { RET((rd32(A0) >> 8) & 31); }
static void vstream_get_stride(Ctx *c) { RET(rd32(A0)); }
static void vstream_get_divisor(Ctx *c) { RET(rd32(A0 + 4)); }
