/*
 * CerezaPC NVN OpenGL Backend — Render Thread Lifecycle & Message Loop
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---------------------------------------------------------------- the render thread */
typedef struct Job { void (*fn)(void *); void *arg; HANDLE done; struct Job *next; LONG64 t0, t1; } Job;      /* t0 / t1: the render thread began / ended it (finding 138) */
static CRITICAL_SECTION g_job_lock;
static Job *g_job_head, *g_job_tail;
static volatile LONG64 g_job_posted_n, g_job_ran_n;      /* finding 138: jobs posted (under g_job_lock) / run by the render thread; jobs run in the order posted */
static HANDLE g_job_event, g_ready_event;
static DWORD g_render_tid;
static HWND g_hwnd;
static HDC g_dc;
static _Thread_local HANDLE t_done;
static void gl_housekeeping(void);
static void (*pf_job_submit)(void *), (*pf_job_present)(void *);
static LONG64 g_joblog_frame, g_joblog_cur, g_joblog_frames = 3;
static void joblog(const char *ev, void (*fn)(void *), const void *arg, LONG64 t);
static int joblog_on(void);
static void joblog_print(void);
static void joblog_slow(LONG64 t0, LONG64 now);
static int g_jl_slow_ms;
static LONG64 g_jl_slow_from;
static inline LONG64 pf_now(void);
static inline void pf_add(int k, LONG64 t0);
enum { PF_WAIT_SUBMIT_ = 13, PF_WAIT_PRESENT_ = 14, PF_WAIT_OTHER_ = 15 };
/* Hitch log (hitch.c, WT_HITCH=<ms>): what the render thread is doing right now, for the watchdog. Two stores per scope. */
extern int g_hitch_ms;
extern volatile const char *g_hitch_rt;
extern volatile uint64_t g_hitch_rt_arg;
void hitch_wait_render(int on); void hitch_frame(long long frame, double ms, int battle); void hitch_report(FILE *out); void hitch_set_render(void);
#define HS_IN(name, arg) const char *hs_p_ = (const char *)g_hitch_rt; uint64_t hs_a_ = g_hitch_rt_arg; g_hitch_rt_arg = (uint64_t)(arg); g_hitch_rt = (name)
#define HS_OUT() (g_hitch_rt = hs_p_, g_hitch_rt_arg = hs_a_)

/* [Recomps#1] finding 138: the game's threads blocked in jobs (gl_run), by kind: 0 SyncWait on the window texture's sync,
 * 1-4 SyncWait on another sync by its result (0 signalled when the job ran, 1 waited for the GPU, 2 timed out, 3 never
 * fenced: sync_wait files these), 5.. any other job by its function. Per kind: [0] calls, ticks [1] queued (posted -> the
 * render thread began it: the jobs posted before it, a job waits for every one of them), [2] ran, [3] woke (job done ->
 * the caller runs), [4] posted while the render thread replayed a submission, [5] submissions queued ahead of it,
 * [6] presents running or queued ahead. Printed every 300 frames ("nvn_jobwait:" lines). */
#define JW_N 16
static void (*volatile g_jw_fn[JW_N])(void *);
static volatile LONG64 g_jw[JW_N][7];
static void (*volatile g_rt_cur)(void *);              /* the job the render thread runs now (NULL: idle) */
static _Thread_local LONG64 t_jw[7];                    /* the last gl_run of this thread, as one row of g_jw */
static int g_fastsync;                                  /* WT_FASTSYNC and its counters (at sync_wait) */
static volatile LONG64 g_fs[11];
static void jw_add(int k, const LONG64 *v) { for (int i = 0; i < 7; i++) InterlockedExchangeAdd64(&g_jw[k][i], v[i]); }
static int jw_kind(void (*fn)(void *)) {
    for (int k = 5; k < JW_N; k++) {
        if (g_jw_fn[k] == fn) return k;
        if (!g_jw_fn[k] && !InterlockedCompareExchangePointer((void *volatile *)&g_jw_fn[k], (void *)(uintptr_t)fn, NULL)) return k;
        if (g_jw_fn[k] == fn) return k;
    }
    return JW_N - 1;
}
static void gl_run(void (*fn)(void *), void *arg) {
    if (GetCurrentThreadId() == g_render_tid) { fn(arg); return; }
    if (!t_done) t_done = CreateEventA(NULL, FALSE, FALSE, NULL);
    Job j = {fn, arg, t_done, NULL};
    LONG64 pf0 = pf_now();
    int jl = joblog_on();
    if (jl) joblog("wait", fn, arg, pf0);
    int subs = 0, pres = 0;
    EnterCriticalSection(&g_job_lock);
    void (*busy)(void *) = g_rt_cur;
    for (Job *q = g_job_head; q; q = q->next) { if (q->fn == g_rb->submit || q->fn == g_rb->submit_async) subs++; else if (q->fn == g_rb->present) pres++; }      /* finding 138 */
    if (g_job_tail) g_job_tail->next = &j; else g_job_head = &j;
    g_job_posted_n++;
    g_job_tail = &j;
    LeaveCriticalSection(&g_job_lock);
    SetEvent(g_job_event);
    hitch_wait_render(1);
    WaitForSingleObject(j.done, INFINITE);
    hitch_wait_render(0);
    LONG64 now = pf_now();
    if (jl) { joblog("resumed", fn, arg, now); if (g_jl_slow_ms) joblog_slow(pf0, now); }
    pf_add(fn == pf_job_submit ? PF_WAIT_SUBMIT_ : fn == pf_job_present ? PF_WAIT_PRESENT_ : PF_WAIT_OTHER_, pf0);
    t_jw[0] = 1; t_jw[1] = j.t0 - pf0; t_jw[2] = j.t1 - j.t0; t_jw[3] = now - j.t1;      /* finding 138 */
    t_jw[4] = busy && (busy == g_rb->submit || busy == g_rb->submit_async); t_jw[5] = subs; t_jw[6] = pres + (busy && busy == g_rb->present);
    if (fn != g_rb->sync_wait) jw_add(jw_kind(fn), t_jw);
}

/* P3: nvnQueueSubmitCommands / FenceSync / Flush do not wait for the render thread (WT_SYNC_SUBMIT=1: they wait, as before).
 * Measured in a battle: the game's main thread calls, per frame, SyncWait x2, SubmitCommands, FenceSync, Flush, then works
 * for about 8 ms and calls PresentTexture; the replay of the submitted commands takes 6-9 ms, during which the main
 * thread used to stand still. NVN itself executes submitted commands later, on the GPU, and the game waits for its
 * fence (SyncWait) before reusing what the commands refer to, so this is the order of events the game was written for.
 * What keeps the result the same as with a waiting submit:
 *   - the jobs run in the order they were issued (one queue); every other job (PresentTexture, SyncWait, texel
 *     reads and writes, Finish, ...) still waits, and so runs after everything issued before it;
 *   - the handles given to SubmitCommands are copied; the command lists themselves were copied when recorded;
 *   - entry points that change or release a host record a queued command may name (programs, textures, pools, samplers,
 *     windows, queues) first wait until the queue is empty (gl_barrier); FinalizeCommandHandle is queued in order;
 *   - guest memory the commands refer to (vertex / uniform / storage buffers, texture storage) is read when the commands
 *     run, as on the console's GPU: the game must not change it before the fence signals, and that rule is the game's own. */
static volatile LONG g_async_pending;
static int g_sync_submit = -1;
static void job_nop(void *arg) { (void)arg; }
static int gl_async_on(void) {
    if (g_sync_submit < 0) g_sync_submit = getenv("WT_SYNC_SUBMIT") != NULL;
    return !g_sync_submit;
}
static void gl_post(void (*fn)(void *), const void *arg, size_t size) {       /* run fn(copy of arg) on the render thread, in order, without waiting */
    if (GetCurrentThreadId() == g_render_tid) { fn((void *)arg); return; }
    Job *j = malloc(sizeof *j + size + 8);
    if (size) memcpy(j + 1, arg, size);
    j->fn = fn; j->arg = j + 1; j->done = NULL; j->next = NULL;
    if (joblog_on()) joblog("post", fn, j->arg, pf_now());
    InterlockedIncrement(&g_async_pending);
    EnterCriticalSection(&g_job_lock);
    if (g_job_tail) g_job_tail->next = j; else g_job_head = j;
    g_job_posted_n++;
    g_job_tail = j;
    LeaveCriticalSection(&g_job_lock);
    SetEvent(g_job_event);
}
static void gl_barrier(void) { if (g_async_pending) gl_run(job_nop, NULL); }   /* everything queued so far has run when this returns */

