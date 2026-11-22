/*
 * CerezaPC NVN OpenGL Backend — Queue & Window Presentation Entrypoints
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 350 lines.
 */

/* ---- queue and window */
static void l1_pipe_after_submit(void); static int l1_pipe_wait(void);
static void queue_submit(Ctx *c) {                      /* (queue, count, handles) */
    SubmitJob j = {(int)A1, P(A2)};
    L1T("SUBMIT %d lists: %llx %llx %llx %llx", (int)A1, A2 && A1 > 0 ? (unsigned long long)rd64(A2) : 0ull, A2 && A1 > 1 ? (unsigned long long)rd64(A2 + 8) : 0ull, A2 && A1 > 2 ? (unsigned long long)rd64(A2 + 16) : 0ull, A2 && A1 > 3 ? (unsigned long long)rd64(A2 + 24) : 0ull);
    { void display_l1_submit(void); display_l1_submit(); }      /* L1: submits between the game's wait for the window texture and its present */
    if (j.count > 0 && A2 && racechk_env()) racechk_submit(j.handles, j.count);
    QueueObj *q = hobj(A0, K_QUEUE);
    if (q && A2) {                              /* what the submitted commands took of the queue's memory (model: see rec; a dispatch's launch descriptor is 0x100 bytes) */
        AcquireSRWLockShared(&g_list_lock);
        for (int i = 0; i < j.count; i++) {
            uint64_t h = j.handles[i];
            uint32_t k = (uint32_t)h - 1;
            if (h && k < (uint32_t)g_list_count && g_lists[k].data) { q->cmd_used += g_lists[k].model_cmd; q->control_used += g_lists[k].model_ctrl; q->compute_used += (LONG64)g_lists[k].dispatches * 0x100; }
        }
        ReleaseSRWLockShared(&g_list_lock);
    }
    if (j.count > 0 && A2 && drawtag_env()) {      /* round 17, TEST (WT_DRAWTAG): the frame WT_SHOT_FIGHT will save: its commands are tagged */
        /* the game polls the pad for frame n AFTER it has submitted the commands whose picture is saved as fight_<n>
         * (submit, next frame's logic and poll, present): the tag is armed by the present that saved fight_<n-1>, so
         * WT_SHOT_FIGHT must name n-1 as well (e.g. 699,700 tags the commands of 700). First form (the pending
         * shot at the submit) tagged nothing: run p17_zvk. */
        extern volatile LONG g_drawtag_next;
        int n = (int)InterlockedExchange(&g_drawtag_next, 0);
        if (n) { if (gl_async_on()) gl_post(job_drawtag, &n, sizeof n); else gl_run(job_drawtag, &n); }
    }
    if (j.count > 0 && A2) {
        if (gl_async_on() && j.count <= 4096) {
            size_t size = sizeof j + (size_t)j.count * 8;
            SubmitJob *copy = malloc(size);
            *copy = j;
            memcpy(copy + 1, j.handles, (size_t)j.count * 8);
            gl_post(g_rb->submit_async, copy, size);
            free(copy);
        } else gl_run(g_rb->submit, &j);
        l1_pipe_after_submit();      /* L1 round 2 (WT_L1_PIPE=1): the picture is complete after this submission: present it now, hold the game here */
    }
}
static void wb_set_textures(Ctx *c) {                   /* (builder, count, textures[]): kept in the builder (0x40 bytes) */
    int n = (int)A1 < 6 ? (int)A1 : 6;
    wr8(A0, (uint8_t)n);
    for (int i = 0; i < n; i++) wr64(A0 + 8 + (uint64_t)i * 8, rd64(A2 + (uint64_t)i * 8));
}
/* Track V/O session 9: the textures of every window the game made (for the Vulkan back end's resolution scale: nvn_vk_draw.c wintex_is). */
static Tex *g_window_tex[16];
static volatile int g_window_tex_n;
int nvn_front_tex_is_window(const Tex *t) { for (int i = 0; i < g_window_tex_n; i++) if (g_window_tex[i] == t) return 1; return 0; }
static void win_initialize(Ctx *c) {                    /* (window, builder) */
    Window *w = hnew(A0, K_WIN, sizeof *w);
    w->count = (int)(rd32(A1) & 0xff) <= 6 ? (int)(rd32(A1) & 0xff) : 0;
    w->interval = rd8(A1 + 4); w->nactive = rd8(A1 + 5); w->native = rd64(A1 + 56);
    display_set_interval(w->interval);
    for (int i = 0; i < w->count; i++) w->tex[i] = hobj(rd64(A1 + 8 + (uint64_t)i * 8), K_TEX);
    for (int i = 0; i < w->count; i++) if (g_window_tex_n < 16) g_window_tex[g_window_tex_n++] = w->tex[i];
    if (g_vk && w->count && w->tex[0]) { void nvn_vk_rs_base(int w, int h); nvn_vk_rs_base(w->tex[0]->b.width, w->tex[0]->b.height); }   /* [Recomps#1] resolution scale: the game's screen size */
    printf("nvn_gl: window with %d textures", w->count);
    if (w->count && w->tex[0]) printf(" (%dx%d format 0x%x)", w->tex[0]->b.width, w->tex[0]->b.height, w->tex[0]->b.format);
    printf("\n");
    RET(1);
}
static void win_acquire(Ctx *c) {                       /* (window, sync, int *textureIndex) -> 0 = success */
    static volatile LONG next;
    Window *w = hobj(A0, K_WIN);
    L1T("window acquire (index %d)", (int)((next + 1) % 3));
    if (A2) wr32(A2, (uint32_t)(InterlockedIncrement(&next) % (w && w->count ? (w->nactive ? w->nactive : w->count) : 2)));
    InterlockedExchangePointer(&g_window_sync, A1 ? hobj(A1, K_SYNC) : NULL);        /* P3 round 3: nvnSyncWait on it = wait for the refresh that frees the texture */
    if (w && A2 && A1) { extern Window *g_l1_acq_win; extern volatile LONG g_l1_acq_idx, g_l1_acq_new; g_l1_acq_win = w; g_l1_acq_idx = (LONG)rd32(A2); InterlockedExchange(&g_l1_acq_new, 1); }      /* L1: early present */
    display_clock_sample(A2);
    RET(0);
}
static void queue_acquire(Ctx *c) { c->x[0] = c->x[1]; c->x[1] = 0; win_acquire(c); }      /* nvnQueueAcquireTexture(queue, window, int *textureIndex) */
static void win_set_crop(Ctx *c) { Window *w = hobj(A0, K_WIN); if (w) { w->crop[0] = (int)A1; w->crop[1] = (int)A2; w->crop[2] = (int)A3; w->crop[3] = (int)A4; } }
/* Session 13, TEST ONLY: WT_SHOT_FIGHT=<n>[,<n>...] (nnhid.c counts the fight frames at the pad poll): the present the game
 * queues next after the poll that reached fight frame n is saved as fight_<n>.bmp in WT_SHOT_DIR by whichever back end runs. */
static volatile LONG g_fight_shot;
void nvn_front_shot_fight(int n) { InterlockedExchange(&g_fight_shot, n); }
int nvn_front_shot_pending(void) { return (int)g_fight_shot; }      /* round 17 (WT_DRAWTAG): the fight frame the next queued present will be saved as, 0 = none */
unsigned long nvn_front_present_tid(void) { return g_pf_main_tid; }      /* the game thread that queues the presents (the stall log of nvn_vk_wd.c) */
/* Session 14 (display.c, the vsync thread at a tick): the present the Vulkan back end kept for this tick, as a job of the
 * render thread (in order with the other jobs; nobody waits for it). */
void nvn_vk_present_flush_job(void *arg);              /* nvn_vk_draw.c */
void nvn_front_post_present_flush(void) { if (g_vk) gl_post(nvn_vk_present_flush_job, NULL, 0); }
void nvn_vk_fg_flush_job(void *arg);                   /* nvn_vk_draw.c */
void nvn_front_post_fg_flush(void) { if (g_vk) gl_post(nvn_vk_fg_flush_job, NULL, 0); }      /* [witchtime] frame generation: the real frame, half a frame after the generated one (nvn_vk_fg.c's timer thread) */
/* [witchtime] the PC settings menu (pcmenu.c, its own thread): its picture once more, as a job of the render thread */
void nvn_vk_pcmenu_job(void *arg);                    /* nvn_vk_pcmenu.c */
int nvn_front_post_pcmenu(void) { if (g_vk) gl_post(nvn_vk_pcmenu_job, NULL, 0); return g_vk; }
/* ---- Track L1 (input latency), early present. The game submits the commands of a frame's picture BEFORE it waits for the
 * window texture (nvnSyncWait on the acquire sync = display_wait_refresh), then reads the pad, runs that frame's logic and
 * only then calls nvnQueuePresentTexture for the picture it had finished before the wait (measured: tests\logs\vk13_l1t_*,
 * `l1-submit:` 0 submits between the wait and the present in every fight frame). With WT_L1_EARLY=1 (graphics.ini
 * latency = early | lowest) that picture is handed to the window when the wait BEGINS, for the tick the game waits for (the
 * hold of session 14 keeps it until then), instead of one tick later; the game's own present of the same texture then only
 * does the pacing bookkeeping. If the game does not present that texture next, the early present is counted as a miss. */
Window *g_l1_acq_win;
volatile LONG g_l1_acq_idx, g_l1_acq_new;
static Window *volatile g_l1_early_win;
static volatile LONG g_l1_early_idx;
static LONG64 g_l1_early_n, g_l1_early_miss;
static void l1_early_present(void) {
    int display_l1_early(void);
    if (!g_vk || !display_l1_early() || !InterlockedExchange(&g_l1_acq_new, 0)) return;
    Window *w = g_l1_acq_win;
    if (!w) return;
    if (g_l1_early_win) { g_l1_early_win = NULL; g_l1_early_miss++; }
    PresentJob j = {w, (int)g_l1_acq_idx};
    /* the picture of THIS acquire is the one rendered since the last present: the index the game acquired at the end of its
     * previous frame was the target of the commands it submitted since; present it */
    g_l1_early_win = w; g_l1_early_idx = j.index;
    g_l1_early_n++;
    gl_post(g_rb->present, &j, sizeof j);
}
/* L1 round 2, PIPE (WT_L1_PIPE=1): measured (WT_L1_TRACE, tests\logs\vk13_l1t_tr1.log): after its present the game
 * acquires the next window texture, waits for it (nvnSyncWait on the acquire sync) and for the previous frame's fence,
 * then ends the command buffers its "render dispatch" thread recorded during the previous frame plus one of its own and
 * submits them in ONE call, then runs the next frame (task workers, pad poll, logic) and only then presents that picture. The picture is complete after that submission
 * (l1-submit: no other submission before the present). Pipe: the window wait returns at once; right after that submission
 * the picture goes to the render thread for the next tick and the GAME is held there until that tick (display_wait_refresh),
 * i.e. before its next pad poll as before; the game's later present of the same texture only does the bookkeeping.
 * Saves one whole frame of the game's two. */
static int g_l1_pipe = -1;
static volatile LONG g_l1_pipe_pending;
static int l1_pipe_on(void) { if (g_l1_pipe < 0) { const char *e = getenv("WT_L1_PIPE"); int display_l1_pipe_default(void); g_l1_pipe = e ? atoi(e) != 0 : display_l1_pipe_default(); printf("nvn: pipe (picture presented right after the game's frame submission, game held there) %s%c", g_l1_pipe ? "ON" : "off", 10); } return g_l1_pipe && g_vk; }
static volatile LONG g_l1_sh_pending;
static int l1_pipe_wait(void) {
    InterlockedExchange(&g_l1_sh_pending, 1);
    if (!l1_pipe_on() || !g_l1_acq_win) return 0;
    InterlockedExchange(&g_l1_pipe_pending, 1);
    return 1;
}
static void l1_nop_job(void *arg) { (void)arg; }
static void l1_pipe_after_submit(void) {
    { static int sh = -1; if (sh < 0) sh = getenv("WT_L1_SUBMIT_HOLD") && atoi(getenv("WT_L1_SUBMIT_HOLD")); if (sh && !g_l1_pipe && InterlockedExchange(&g_l1_sh_pending, 0)) gl_run(l1_nop_job, NULL); }      /* TEST: old path, but the game waits until the render thread has replayed this submission (is the old picture a race with the game's next frame?) */
    if (!InterlockedExchange(&g_l1_pipe_pending, 0)) return;
    Window *w = g_l1_acq_win;
    if (!w) { display_wait_refresh(); return; }
    if (g_l1_early_win) { g_l1_early_win = NULL; g_l1_early_miss++; }
    PresentJob j = {w, (int)g_l1_acq_idx};
    g_l1_early_win = w; g_l1_early_idx = j.index;
    g_l1_early_n++;
    { void display_present_plan(int vulkan); display_present_plan(g_vk); }
    gl_post(g_rb->present, &j, sizeof j);
    display_wait_refresh();
}
void nvn_l1_report(FILE *out) { if (g_l1_early_n || g_l1_early_miss) fprintf(out, "l1: early presents %lld, game presents that did not match an early present %lld%c", (long long)g_l1_early_n, (long long)g_l1_early_miss, 10); }
static void queue_present(Ctx *c) {                     /* (queue, window, textureIndex) */
    PresentJob j = {hobj(A1, K_WIN), (int)A2};
    L1T("PRESENT texture %d", (int)A2);
    g_pf_main_tid = GetCurrentThreadId();
    if (g_l1_early_win && g_l1_early_win == j.win && g_l1_early_idx == j.index) {      /* L1: this picture was presented at the game's wait already: only the pacing bookkeeping */
        g_l1_early_win = NULL;
        if (g_l1_pipe) {      /* round 2: planned and held at the submission already; a picture wanted by WT_SHOT_FIGHT is saved by presenting the same texture again (test only) */
            if (g_fight_shot) { void nvn_vk_shot_job(void *arg); j.shot_fight = (int)InterlockedExchange(&g_fight_shot, 0); gl_run(nvn_vk_shot_job, &j); }
        } else {
        display_before_present();
        { void display_present_plan(int vulkan); display_present_plan(g_vk); }
        }
        { void display_l1_early_skip(void); display_l1_early_skip(); }
        display_pace();
        return;
    }
    if (g_l1_early_win) { g_l1_early_win = NULL; g_l1_early_miss++; }
    if (g_fight_shot) j.shot_fight = (int)InterlockedExchange(&g_fight_shot, 0);      /* session 13 (test, WT_SHOT_FIGHT): bound here, on the game's thread, so that both renderers save the same game frame */
    if (j.shot_fight && drawtag_env()) InterlockedExchange(&g_drawtag_next, j.shot_fight + 1);      /* round 17 (WT_DRAWTAG): the next submission is the next fight frame's */
    display_before_present();
    { void display_present_plan(int vulkan); display_present_plan(g_vk); }      /* session 14: the tick this frame is shown at, decided before the present (display.c) */
    gl_run(g_rb->present, &j);
    display_pace();
}
