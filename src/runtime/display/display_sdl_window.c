/*
 * CerezaPC Host Display — SDL3 window (Linux, macOS): making the window, applying the PC menu's changes, its event
 * loop (a thread of its own on Linux, the first thread on macOS). Included by display.c only when not _WIN32
 * (Windows: display_win32.c).
 */

/* window / width / height changed in the PC menu (pcmenu.c): SDL's window calls are made on the window's thread, at
 * the event pushed here (borderless and fullscreen are both SDL's desktop fullscreen, as at the start). 1 = it will be done. */
static Uint32 g_apply_ev;
int display_window_apply(void) {
    SDL_Event e;
    if (!g_hwnd || (!g_apply_ev && !(g_apply_ev = SDL_RegisterEvents(1)))) return 0;
    memset(&e, 0, sizeof e); e.type = g_apply_ev;
    return SDL_PushEvent(&e);
}
/* the PC menu: the pointer in the window's pixels, as the window's motion events left it (synthetic ones too, as the key
 * state above); 0 = not known or not over the window */
static volatile LONG g_ptr_x = -1, g_ptr_y = -1;
int display_mouse_pixels(int *x, int *y) {
    SDL_Window *w = (SDL_Window *)g_hwnd;
    if (!w || !has_focus(w) || g_ptr_x < 0) return 0;
    float d = SDL_GetWindowPixelDensity(w);
    *x = (int)(g_ptr_x * d); *y = (int)(g_ptr_y * d);
    return 1;
}
static void window_apply(SDL_Window *w) {
    const GfxOptions *go = gfx_options();
    SDL_SetWindowFullscreen(w, go->window_mode != 0);
    if (!go->window_mode) SDL_SetWindowSize(w, go->width, go->height);
    int pw = 0, ph = 0;
    SDL_SyncWindow(w);                                   /* (waits for the compositor, at most about a second) */
    SDL_GetWindowSizeInPixels(w, &pw, &ph);
    printf("display: window %s, client %dx%d pixels now%c", go->window_mode ? "desktop fullscreen" : "windowed", pw, ph, 10);
}
#ifdef __APPLE__
/* macOS: App Nap. A program whose window is hidden or covered and that plays no sound gets its timers held
 * back by the system: the refresh clock's thread (vsync_thread) then woke up to 100 ms late, 24 fps in a Shibuya fight
 * that runs at 60 (a test run with WT_SHOW=0 and WT_AUDIO_MUTE=1; with the audio device open it did not happen). An
 * activity of the "user initiated, latency critical" kind, held for the whole run, tells the system not to. Through the
 * Objective-C runtime's C functions, declared here: its headers have a BOOL of their own. */
extern void *objc_getClass(const char *name);
extern void *sel_registerName(const char *name);
extern void objc_msgSend(void);
static void no_app_nap(void) {
    void *pi_class = objc_getClass("NSProcessInfo"), *str_class = objc_getClass("NSString");
    if (!pi_class || !str_class) return;
    void *pi = ((void *(*)(void *, void *))objc_msgSend)(pi_class, sel_registerName("processInfo"));
    void *reason = ((void *(*)(void *, void *, const char *))objc_msgSend)(str_class, sel_registerName("stringWithUTF8String:"), "the game is running");
    const uint64_t user_initiated = 0x00FFFFFFull, latency_critical = 0xFF00000000ull;      /* NSActivityUserInitiated | NSActivityLatencyCritical */
    void *activity = pi ? ((void *(*)(void *, void *, uint64_t, void *))objc_msgSend)(pi, sel_registerName("beginActivityWithOptions:reason:"), user_initiated | latency_critical, reason) : NULL;
    if (activity) ((void *(*)(void *, void *))objc_msgSend)(activity, sel_registerName("retain"));      /* never ended */
}
#endif
/* the window, made or taken over; then its events, one at a time (window_event). On Linux both on a thread of their own
 * (window_thread); on macOS on the program's first thread, the only one AppKit works on (display_init, display_main_wait) */
static SDL_Window *window_open(void) {
#ifdef __APPLE__
    no_app_nap();
    /* MoltenVK turns a Vulkan command buffer into Metal calls when it is submitted, on the submitting thread: 1.9 ms of the
     * render thread's 7 ms in a Shibuya fight frame. With this it does that on a thread of its own and vkQueueSubmit returns
     * at once (frame_rate = 120 on an M5 Pro: 118.7 -> 119.8 fps, the replay 4.1 -> 2.6 ms). Set to 1 by hand: as before. */
    if (!getenv("MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS")) _putenv_s("MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS", "0");
    {   /* macOS: SDL looks for the Vulkan loader in the system's folders only; Homebrew's is where plat_posix.c finds it too */
        const char *brew = getenv("HOMEBREW_PREFIX");
        const char *const dirs[] = { brew && *brew ? brew : "/opt/homebrew", "/usr/local" };
        for (int i = 0; i < 2 && !SDL_GetHint(SDL_HINT_VULKAN_LIBRARY); i++) {
            char path[MAX_PATH];
            snprintf(path, sizeof path, "%s/lib/libvulkan.1.dylib", dirs[i]);
            if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) SDL_SetHint(SDL_HINT_VULKAN_LIBRARY, path);
        }
    }
#endif
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) { printf("display: SDL video cannot start: %s%c", SDL_GetError(), 10); fflush(stdout); ExitProcess(5); }
    const GfxOptions *go = gfx_options();
    const char *show = getenv("WT_SHOW");
    int visible = show ? atoi(show) != 0 : 1;
    snprintf(g_title, sizeof g_title, "%s", getenv("WT_TITLE") ? getenv("WT_TITLE") : "Cereza Origins");
    SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (go->window_mode ? SDL_WINDOW_FULLSCREEN : 0) | (visible ? 0 : SDL_WINDOW_HIDDEN);
   
    SDL_Window *w = (SDL_Window *)SDL_GetPointerProperty(SDL_GetGlobalProperties(), "cereza.window", NULL);
    if (w) {
        SDL_SetWindowTitle(w, g_title);
        window_apply(w);
        if (visible) SDL_ShowWindow(w);
    } else w = SDL_CreateWindow(g_title, go->width, go->height, flags);
    if (!w) { printf("display: the window cannot be made: %s%c", SDL_GetError(), 10); fflush(stdout); ExitProcess(5); }
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(w, &pw, &ph);
    printf("display: window %s, client %dx%d pixels (SDL %s video%s)%c", go->window_mode ? "desktop fullscreen" : "windowed", pw, ph,
           SDL_GetCurrentVideoDriver(), visible ? "" : ", hidden (WT_SHOW=0)", 10);
    {   /* aspect_ratio = auto: the window's shape; borderless / fullscreen: the monitor's (the window may not have its size yet) */
        const SDL_DisplayMode *dm = go->window_mode ? SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(w)) : NULL;
        gfx_aspect_window(dm ? dm->w : pw, dm ? dm->h : ph);
    }
    g_hwnd = (HWND)w;
    InterlockedExchange(&g_ready, 1);
    { const char *ks = getenv("WT_KBM_SCRIPT"); if (ks && ks[0]) { g_kbm_test = 1; CreateThread(NULL, 0, kbm_script_thread, (LPVOID)ks, 0, NULL); } }
    return w;
}
static void window_event(SDL_Window *w, const SDL_Event *ev) {
    static float fx, fy;
    SDL_Event e = *ev;
    {
        if ((e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) && e.key.scancode < SDL_SCANCODE_COUNT) g_keys[e.key.scancode] = e.key.down;
        if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) __atomic_fetch_or(&g_mbtn, SDL_BUTTON_MASK(e.button.button), __ATOMIC_SEQ_CST);
        if (e.type == SDL_EVENT_MOUSE_BUTTON_UP) __atomic_fetch_and(&g_mbtn, ~SDL_BUTTON_MASK(e.button.button), __ATOMIC_SEQ_CST);
        if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST) { memset((void *)g_keys, 0, sizeof g_keys); g_mbtn = 0; }      /* nothing stays held */
        if (e.type == SDL_EVENT_MOUSE_MOTION && !g_mouse_grab) { g_ptr_x = (LONG)e.motion.x; g_ptr_y = (LONG)e.motion.y; }      /* (a captured pointer has no place) */
        if (e.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) g_ptr_x = g_ptr_y = -1;
        if (e.type == SDL_EVENT_MOUSE_MOTION && g_mouse_grab) {
            fx += e.motion.xrel; fy += e.motion.yrel;         /* whole pixels to the camera, the rest kept */
            int dx = (int)fx, dy = (int)fy;
            fx -= (float)dx; fy -= (float)dy;
            InterlockedAdd(&g_mdx, dx); InterlockedAdd(&g_mdy, dy);
        }
        if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && g_mouse_want && !g_mouse_grab && has_focus(w)) {
            g_mouse_grab = 1;                        /* the capturing click is not the game's (display_mouse_hold) */
            InterlockedExchange(&g_mouse_hold, 1);
            sdl_mouse_update(w);
        }
        if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE && g_mouse_grab && !(SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN)) {
            g_mouse_grab = 0;
            sdl_mouse_update(w);
        }
        if (g_apply_ev && e.type == g_apply_ev) { window_apply(w); return; }
        if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {   /* as WM_CLOSE: nn::oe decides */
            printf("\nwindow closed by the user after %lld frames\n", (long long)g_frames);
            { extern volatile LONG g_display_close; InterlockedExchange(&g_display_close, 1); }
            if (!oe_exit_request()) report_and_exit(0);
        }
    }
}
#ifdef __APPLE__
/* macOS: the window's events while the program's first thread waits for the thread `t` (boot.c, in place of
 * WaitForSingleObject): WAIT_OBJECT_0 when it has ended, WAIT_TIMEOUT after `ms` */
DWORD display_main_wait(HANDLE t, DWORD ms) {
    SDL_Window *w = (SDL_Window *)g_hwnd;
    ULONGLONG end = GetTickCount64() + ms;
    while (WaitForSingleObject(t, 0) != WAIT_OBJECT_0) {
        if (ms != INFINITE && GetTickCount64() >= end) return WAIT_TIMEOUT;
        SDL_Event e;
        int got = SDL_WaitEventTimeout(&e, 20);
        sdl_mouse_update(w);
        if (got) window_event(w, &e);
    }
    return WAIT_OBJECT_0;
}
#else
static DWORD WINAPI window_thread(LPVOID arg) {
    (void)arg;
    SDL_Window *w = window_open();
    for (;;) {
        SDL_Event e;
        int got = SDL_WaitEventTimeout(&e, 20);
        sdl_mouse_update(w);                         /* also when display_mouse_want changed (nnhid.c, any thread) */
        if (got) window_event(w, &e);
    }
    return 0;
}
#endif
