/*
 * CerezaPC Host Display — Window & Mouse Management
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 350 lines.
 */

/* [Recomps#1] The mouse camera (nnhid.c mouse_stick, controllers.ini [keyboard] mouse_camera): raw mouse movement is gathered
 * here (WM_INPUT) and taken by the pad poll, only while the mouse is captured. Captured = the cursor hidden over the picture
 * and held inside the window (ClipCursor). A window that fills its monitor (borderless / fullscreen) captures it as soon as
 * it is in front; a smaller window only after a click into the picture, so the title bar stays reachable for moving the
 * window (the user could not drag it: the clip pulled the cursor back). Esc (pause), losing the foreground (Alt+Tab, a click
 * elsewhere) and the end of the game let it go. The click that captures is not passed to the game (display_mouse_hold). */
void display_mouse_want(int on) {
    InterlockedExchange(&g_mouse_want, on);
    if (g_hwnd) PostMessageA(g_hwnd, WM_APP + 7, 0, 0);       /* the window thread applies it */
}
void display_mouse_take(int *dx, int *dy) { *dx = InterlockedExchange(&g_mdx, 0); *dy = InterlockedExchange(&g_mdy, 0); }
int display_mouse_hold(void) {                              /* 1 while the buttons of the capturing click are still down */
    if (!g_mouse_hold) return 0;
    static const int b[5] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
    for (int i = 0; i < 5; i++) if (GetAsyncKeyState(b[i]) & 0x8000) return 1;
    InterlockedExchange(&g_mouse_hold, 0);
    return 0;
}
static void mouse_clip(HWND h, int on) {
    if (on) { RECT r; GetClientRect(h, &r); MapWindowPoints(h, NULL, (POINT *)&r, 2); ClipCursor(&r); }
    else if (g_mouse_clipped) ClipCursor(NULL);
    g_mouse_clipped = on;
}
static void mouse_release(void) { if (g_mouse_clipped) ClipCursor(NULL); }
static int fills_monitor(HWND h) {
    MONITORINFO mi = { sizeof mi };
    RECT r;
    if (!GetWindowRect(h, &r) || !GetMonitorInfoA(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) return 0;
    return r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom;
}
static void mouse_update(HWND h) {
    int front = g_mouse_want && GetForegroundWindow() == h && !IsIconic(h);
    if (!front) g_mouse_grab = 0;
    else if (fills_monitor(h)) g_mouse_grab = 1;
    if (!g_mouse_grab) { InterlockedExchange(&g_mdx, 0); InterlockedExchange(&g_mdy, 0); }
    mouse_clip(h, front && g_mouse_grab);
}
/* [Recomps#1] finding 131: DPI awareness. Without it Windows gives a program on a scaled screen (125 %, 150 %, 300 % ...)
 * a virtual screen of fewer pixels and enlarges its picture: a player's 4K screen at 300 % gave the borderless window and
 * the swapchain 1280 x 720, stretched 3x (blurring whatever resolution_scale drew; with Windows HDR on, Vulkan's picture was
 * also dim there, not explained yet). Now the process is DPI aware (per monitor v2, else per monitor, else system) before
 * its first window: borderless / fullscreen get the monitor's real pixels, and a windowed size from graphics.ini is scaled
 * by the monitor's scaling, so the window keeps the size it had. WT_DPI_AWARE=0: as before (Windows scales the picture).
 * TEST: WT_DPI=<dpi> sizes the window as on a monitor of that DPI (96 = 100 %). */

static char g_title[96];


#ifdef _WIN32
static DWORD WINAPI window_thread(LPVOID arg) {
    (void)arg;
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "witchtime_window";   /* [witchtime] */
    wc.style = CS_OWNDC;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = (HICON)LoadImageA(wc.hInstance, MAKEINTRESOURCEA(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);   /* [Recomps#1] the game's icon (scripts/make_icon.py), NULL without it */
    RegisterClassA(&wc);
    /* Track O: window mode and size from config\graphics.ini (gfx_options.c). borderless / fullscreen: a frameless window
     * over the primary monitor (fullscreen: also topmost). */
    const GfxOptions *go = gfx_options();
    DWORD style = go->window_mode ? WS_POPUP : WS_OVERLAPPEDWINDOW;
    int cw = go->width, ch = go->height, px = CW_USEDEFAULT, py = CW_USEDEFAULT;
    POINT origin = {0, 0};
    UINT dpi = dpi_of(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), 1);
    if (go->window_mode) {
        MONITORINFO mi;
        memset(&mi, 0, sizeof mi); mi.cbSize = sizeof mi;
        if (GetMonitorInfoA(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), &mi)) { cw = mi.rcMonitor.right - mi.rcMonitor.left; ch = mi.rcMonitor.bottom - mi.rcMonitor.top; px = mi.rcMonitor.left; py = mi.rcMonitor.top; }
    } else { cw = MulDiv(cw, (int)dpi, 96); ch = MulDiv(ch, (int)dpi, 96); }      /* finding 131: the size it had when Windows scaled it */
    RECT r = {0, 0, cw, ch};
    adjust_rect(&r, style, dpi_of(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), 0));      /* the frame at the monitor's real scaling */
    printf("display: window %s, client %dx%d (graphics.ini; the screen's scaling %u %%%s)\n", go->window_mode == 2 ? "fullscreen (borderless, topmost)" : go->window_mode ? "borderless" : "windowed", cw, ch,
           dpi * 100 / 96, go->window_mode ? ": the monitor's real pixels" : dpi != 96 ? ": graphics.ini's size scaled by it" : "");
    /* Only the copy a person plays (cereza-game.exe, or WT_SHOW=1) gets a window on screen;
     * test copies started under any other name keep theirs off-screen and out of the taskbar, so automated
     * runs do not cover the desktop. WT_TITLE names the window. */
    char exe[MAX_PATH] = "";
    GetModuleFileNameA(NULL, exe, sizeof exe);
    const char *base = strrchr(exe, '\\') ? strrchr(exe, '\\') + 1 : exe, *show = getenv("WT_SHOW");
    int visible = show ? atoi(show) != 0 : !_stricmp(base, "cereza-game.exe");   /* [Recomps#1] our exe: on screen (WT_SHOW=0 hides) */
    snprintf(g_title, sizeof g_title, "%s", getenv("WT_TITLE") ? getenv("WT_TITLE") : "CerezaOrigins");   /* [witchtime] window title */
    if (visible)
        g_hwnd = CreateWindowExA(go->window_mode == 2 ? WS_EX_TOPMOST : 0, wc.lpszClassName, g_title, style | WS_VISIBLE, px, py, r.right - r.left,
                                 r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
    else {
        g_hwnd = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, g_title, style, -32000, -32000,
                                 r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
        ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
    }
    if (wc.hIcon) SendMessageA(g_hwnd, WM_SETICON, ICON_SMALL, (LPARAM)LoadImageA(wc.hInstance, MAKEINTRESOURCEA(1), IMAGE_ICON,   /* [Recomps#1] title bar size */
                                                                                GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    if (visible) {                                   /* [Recomps#1] raw mouse movement for the mouse camera (WM_INPUT, foreground only) */
        RAWINPUTDEVICE rid = {1, 2, 0, g_hwnd};       /* generic desktop, mouse */
        RegisterRawInputDevices(&rid, 1, sizeof rid);
        atexit(mouse_release);
    }
    gfx_aspect_window(cw, ch);                       /* [witchtime] aspect_ratio = auto: the client size (borderless / fullscreen: the monitor) */
    InterlockedExchange(&g_ready, 1);
    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageA(&msg); }
    return 0;
}

int display_window_apply(void) { return 0; }      /* [witchtime] Windows: the PC menu's window changes apply at the next start (pcmenu.c says so) */

#else
/* [witchtime] window / width / height changed in the PC menu (pcmenu.c): SDL's window calls are made on the window's thread, at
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
/* [witchtime] macOS: App Nap. A program whose window is hidden or covered and that plays no sound gets its timers held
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
    {   /* [witchtime] aspect_ratio = auto: the window's shape; borderless / fullscreen: the monitor's (the window may not have its size yet) */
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
#endif

