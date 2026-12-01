/*
 * CerezaPC Host Display — Windows window (Win32): DPI awareness, the window procedure, the mouse capture over
 * ClipCursor and the window thread. Included by display.c only on _WIN32 (Linux/macOS: display_sdl_*.c).
 */

static int g_dpi_aware;
static void dpi_aware_init(void) {
    const char *e = getenv("WT_DPI_AWARE"), *how = "no";
    if (e && !atoi(e)) { printf("display: DPI awareness off (WT_DPI_AWARE=0): on a scaled screen Windows enlarges the picture\n"); return; }
    HMODULE u = GetModuleHandleA("user32.dll"), s;
    BOOL (WINAPI *ctx)(HANDLE) = u ? (BOOL (WINAPI *)(HANDLE))(void *)GetProcAddress(u, "SetProcessDpiAwarenessContext") : NULL;
    HRESULT (WINAPI *pa)(int) = NULL;
    if (ctx && ctx((HANDLE)(LONG_PTR)-4)) how = "per monitor (v2)";      /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */
    else if ((s = LoadLibraryA("shcore.dll")) != NULL && (pa = (HRESULT (WINAPI *)(int))(void *)GetProcAddress(s, "SetProcessDpiAwareness")) != NULL && pa(2) == S_OK) how = "per monitor";
    else if (SetProcessDPIAware()) how = "system";
    g_dpi_aware = IsProcessDPIAware();               /* also when compatibility settings or a manifest had set it already */
    printf("display: DPI aware: %s%s\n", g_dpi_aware ? how : "no", g_dpi_aware && !strcmp(how, "no") ? " (set before us: compatibility settings)" : "");
}
static UINT dpi_of(HMONITOR m, int test) {           /* the monitor's scaling as a DPI (96 = 100 %); test: WT_DPI wins */
    const char *t = test ? getenv("WT_DPI") : NULL;
    UINT x = 96, y = 96;
    if (t && atoi(t) >= 48) return (UINT)atoi(t);
    if (!g_dpi_aware) return 96;
    HMODULE s = LoadLibraryA("shcore.dll");
    HRESULT (WINAPI *gd)(HMONITOR, int, UINT *, UINT *) = s ? (HRESULT (WINAPI *)(HMONITOR, int, UINT *, UINT *))(void *)GetProcAddress(s, "GetDpiForMonitor") : NULL;
    if (gd && gd(m, 0, &x, &y) == S_OK && x >= 48) return x;      /* MDT_EFFECTIVE_DPI */
    HDC dc = GetDC(NULL);
    int v = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(NULL, dc);
    return v >= 48 ? (UINT)v : 96;
}
static void adjust_rect(RECT *r, DWORD style, UINT dpi) {   /* the frame around a client rect, at the window's DPI */
    HMODULE u = GetModuleHandleA("user32.dll");
    BOOL (WINAPI *af)(RECT *, DWORD, BOOL, DWORD, UINT) = u && g_dpi_aware ? (BOOL (WINAPI *)(RECT *, DWORD, BOOL, DWORD, UINT))(void *)GetProcAddress(u, "AdjustWindowRectExForDpi") : NULL;
    if (!af || !af(r, style, FALSE, 0, dpi)) AdjustWindowRect(r, style, FALSE);
}
static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == 0x02E0) {                               /* WM_DPICHANGED (finding 131): a window moved to a monitor of another scaling */
        if (!gfx_options()->window_mode) { const RECT *s = (const RECT *)l; SetWindowPos(h, NULL, s->left, s->top, s->right - s->left, s->bottom - s->top, SWP_NOZORDER | SWP_NOACTIVATE); }
        return 0;                                    /* borderless / fullscreen: the monitor's pixels did not change */
    }
    if (m == WM_INPUT) {
        if (g_mouse_want && g_mouse_grab) {
            RAWINPUT ri;
            UINT n = sizeof ri;
            if (GetRawInputData((HRAWINPUT)l, RID_INPUT, &ri, &n, sizeof(RAWINPUTHEADER)) != (UINT)-1 && ri.header.dwType == RIM_TYPEMOUSE
                && !(ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
                InterlockedAdd(&g_mdx, ri.data.mouse.lLastX); InterlockedAdd(&g_mdy, ri.data.mouse.lLastY);
                if (!g_mouse_clipped) mouse_update(h);
            }
        }
        return DefWindowProcA(h, m, w, l);
    }
    if ((m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN || m == WM_XBUTTONDOWN) && g_mouse_want && !g_mouse_grab
        && GetForegroundWindow() == h) {
        g_mouse_grab = 1;
        InterlockedExchange(&g_mouse_hold, 1);
        mouse_update(h);
    }
    if (m == WM_KEYDOWN && w == VK_ESCAPE && g_mouse_grab && !fills_monitor(h)) { g_mouse_grab = 0; mouse_update(h); }
    if (m == WM_APP + 7 || m == WM_ACTIVATE || m == WM_SIZE || m == WM_MOVE) { mouse_update(h); if (m == WM_APP + 7) return 0; }
    if (m == WM_SETCURSOR && g_mouse_want && g_mouse_grab && LOWORD(l) == HTCLIENT && GetForegroundWindow() == h) { SetCursor(NULL); return TRUE; }
    if (m == WM_CLOSE) {                             /* the exit request: nn::oe decides (nnmisc.c oe_exit_request) whether the game ends now or after its exit-request handling section */
        mouse_release();
        printf("\nwindow closed by the user after %lld frames\n", (long long)g_frames);
        { extern volatile LONG g_display_close; InterlockedExchange(&g_display_close, 1); }      /* a hold of ours (the first-run shader preparation) ends at once */
        if (!oe_exit_request()) report_and_exit(0);
        return 0;
    }
    if (m == WM_ERASEBKGND) return 1;
    return DefWindowProcA(h, m, w, l);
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
static DWORD WINAPI window_thread(LPVOID arg) {
    (void)arg;
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "cerezapc_window";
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
    snprintf(g_title, sizeof g_title, "%s", getenv("WT_TITLE") ? getenv("WT_TITLE") : "CerezaOrigins");   /* window title */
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
    gfx_aspect_window(cw, ch);                       /* aspect_ratio = auto: the client size (borderless / fullscreen: the monitor) */
    InterlockedExchange(&g_ready, 1);
    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageA(&msg); }
    return 0;
}

int display_window_apply(void) { return 0; }      /* Windows: the PC menu's window changes apply at the next start (pcmenu.c says so) */
