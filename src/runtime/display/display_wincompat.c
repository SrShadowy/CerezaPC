/*
 * CerezaPC Host Display — Windows Compatibility & Win32 Shims
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 350 lines.
 */

#ifdef _WIN32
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
        { extern volatile LONG g_display_close; InterlockedExchange(&g_display_close, 1); }      /* session 14: a hold of ours (the first-run shader preparation) ends at once */
        if (!oe_exit_request()) report_and_exit(0);
        return 0;
    }
    if (m == WM_ERASEBKGND) return 1;
    return DefWindowProcA(h, m, w, l);
}

#else
/* Linux: an SDL3 window with Vulkan (X11 or Wayland), its handle where the HWND goes (nvn_gl.c, nvn_vk.c), and the window
 * calls those files make on it (posix/win32_absent.h). Borderless and fullscreen are SDL's desktop fullscreen. Keys and
 * mouse buttons are kept as the window's events leave them (GetAsyncKeyState below); WT_KBM_SCRIPT feeds synthetic
 * events into the same queue (test aid, kbm_script_thread). */
#include <SDL3/SDL.h>
#include "nnpad.h"
static int g_kbm_test;                       /* WT_KBM_SCRIPT set: the window counts as focused (a hidden test window never gets the focus) */
static int has_focus(SDL_Window *w) { return g_kbm_test || (SDL_GetWindowFlags(w) & SDL_WINDOW_INPUT_FOCUS); }
BOOL GetClientRect(HWND h, RECT *r) {
    int w = 0, hh = 0;
    memset(r, 0, sizeof *r);
    if (!h || !SDL_GetWindowSizeInPixels((SDL_Window *)h, &w, &hh)) return FALSE;   /* pixels: what the swapchain needs */
    r->right = w; r->bottom = hh;
    return TRUE;
}
BOOL IsIconic(HWND h) { return h && (SDL_GetWindowFlags((SDL_Window *)h) & SDL_WINDOW_MINIMIZED) != 0; }
int GetWindowTextA(HWND h, LPSTR out, int n) { const char *t = h ? SDL_GetWindowTitle((SDL_Window *)h) : ""; snprintf(out, (size_t)n, "%s", t ? t : ""); return (int)strlen(out); }
#ifdef __APPLE__
/* macOS: AppKit's window calls are for the main thread only (display_main_wait runs what is handed over here) */
static void SDLCALL title_on_main(void *t) { if (g_hwnd) SDL_SetWindowTitle((SDL_Window *)g_hwnd, t); free(t); }
BOOL SetWindowTextA(HWND h, LPCSTR t) { return h && SDL_RunOnMainThread(title_on_main, strdup(t), false); }
#else
BOOL SetWindowTextA(HWND h, LPCSTR t) { return h && SDL_SetWindowTitle((SDL_Window *)h, t); }
#endif
/* focus: the game window is "the foreground window" while it has the keyboard focus (nnhid.c, nnmisc.c focus rules) */
HWND GetForegroundWindow(void) { return g_hwnd && has_focus((SDL_Window *)g_hwnd) ? g_hwnd : NULL; }
DWORD GetWindowThreadProcessId(HWND h, DWORD *pid) { if (!h || h != g_hwnd) return 0; if (pid) *pid = GetCurrentProcessId(); return 1; }
/* GetAsyncKeyState on the keys and mouse buttons the window's events left down (window thread; cleared when the focus goes):
 * the Windows key codes nnhid.c and controllers.ini use. Not SDL_GetKeyboardState: synthetic events do not reach it. */
static volatile unsigned char g_keys[SDL_SCANCODE_COUNT];
static volatile Uint32 g_mbtn;
static SDL_Scancode vk_scancode(int vk) {
    if (vk >= 'A' && vk <= 'Z') return (SDL_Scancode)(SDL_SCANCODE_A + (vk - 'A'));
    if (vk >= '1' && vk <= '9') return (SDL_Scancode)(SDL_SCANCODE_1 + (vk - '1'));
    if (vk == '0') return SDL_SCANCODE_0;
    if (vk >= 0x70 && vk <= 0x7B) return (SDL_Scancode)(SDL_SCANCODE_F1 + (vk - 0x70));
    if (vk >= 0x61 && vk <= 0x69) return (SDL_Scancode)(SDL_SCANCODE_KP_1 + (vk - 0x61));
    switch (vk) {
    case 0x60: return SDL_SCANCODE_KP_0;          case 0x6A: return SDL_SCANCODE_KP_MULTIPLY; case 0x6B: return SDL_SCANCODE_KP_PLUS;
    case 0x6D: return SDL_SCANCODE_KP_MINUS;      case 0x6E: return SDL_SCANCODE_KP_PERIOD;   case 0x6F: return SDL_SCANCODE_KP_DIVIDE;
    case VK_BACK: return SDL_SCANCODE_BACKSPACE;  case VK_TAB: return SDL_SCANCODE_TAB;        case VK_RETURN: return SDL_SCANCODE_RETURN;
    case VK_ESCAPE: return SDL_SCANCODE_ESCAPE;   case VK_SPACE: return SDL_SCANCODE_SPACE;
    case 0x21: return SDL_SCANCODE_PAGEUP;        case 0x22: return SDL_SCANCODE_PAGEDOWN;    case 0x23: return SDL_SCANCODE_END;
    case 0x24: return SDL_SCANCODE_HOME;          case VK_LEFT: return SDL_SCANCODE_LEFT;     case VK_UP: return SDL_SCANCODE_UP;
    case VK_RIGHT: return SDL_SCANCODE_RIGHT;     case VK_DOWN: return SDL_SCANCODE_DOWN;     case 0x2D: return SDL_SCANCODE_INSERT;
    case 0x2E: return SDL_SCANCODE_DELETE;        case VK_LSHIFT: return SDL_SCANCODE_LSHIFT; case VK_RSHIFT: return SDL_SCANCODE_RSHIFT;
    case VK_LCONTROL: return SDL_SCANCODE_LCTRL;  case VK_RCONTROL: return SDL_SCANCODE_RCTRL; case VK_LMENU: return SDL_SCANCODE_LALT;
    case VK_RMENU: return SDL_SCANCODE_RALT;      case 0xBA: return SDL_SCANCODE_SEMICOLON;   case 0xBB: return SDL_SCANCODE_EQUALS;
    case 0xBC: return SDL_SCANCODE_COMMA;         case 0xBD: return SDL_SCANCODE_MINUS;       case 0xBE: return SDL_SCANCODE_PERIOD;
    case 0xBF: return SDL_SCANCODE_SLASH;         case 0xC0: return SDL_SCANCODE_GRAVE;       case 0xDB: return SDL_SCANCODE_LEFTBRACKET;
    case 0xDC: return SDL_SCANCODE_BACKSLASH;     case 0xDD: return SDL_SCANCODE_RIGHTBRACKET; case 0xDE: return SDL_SCANCODE_APOSTROPHE;
    default: return SDL_SCANCODE_UNKNOWN;
    }
}
SHORT GetAsyncKeyState(int vk) {
    Uint32 mb = g_mbtn;
    const volatile unsigned char *k = g_keys;
    int down;
    switch (vk) {
    case VK_LBUTTON: down = (mb & SDL_BUTTON_LMASK) != 0; break;
    case VK_RBUTTON: down = (mb & SDL_BUTTON_RMASK) != 0; break;
    case VK_MBUTTON: down = (mb & SDL_BUTTON_MMASK) != 0; break;
    case VK_XBUTTON1: down = (mb & SDL_BUTTON_X1MASK) != 0; break;
    case VK_XBUTTON2: down = (mb & SDL_BUTTON_X2MASK) != 0; break;
    case VK_SHIFT: down = k[SDL_SCANCODE_LSHIFT] || k[SDL_SCANCODE_RSHIFT]; break;
    case VK_CONTROL: down = k[SDL_SCANCODE_LCTRL] || k[SDL_SCANCODE_RCTRL]; break;
    case VK_MENU: down = k[SDL_SCANCODE_LALT] || k[SDL_SCANCODE_RALT]; break;
    default: { SDL_Scancode sc = vk_scancode(vk); down = sc != SDL_SCANCODE_UNKNOWN && k[sc]; }
    }
    return down ? (SHORT)0x8000 : 0;
}
/* the mouse camera's capture rule (see g_mouse_want above): SDL's relative mode hides the cursor and gives raw motion */
static void sdl_mouse_update(SDL_Window *w) {
    SDL_WindowFlags f = SDL_GetWindowFlags(w);
    int front = g_mouse_want && has_focus(w) && !(f & SDL_WINDOW_MINIMIZED);
    if (!front) g_mouse_grab = 0;
    else if (f & SDL_WINDOW_FULLSCREEN) g_mouse_grab = 1;
    if (!g_mouse_grab) { InterlockedExchange(&g_mdx, 0); InterlockedExchange(&g_mdy, 0); }
    if (g_mouse_clipped != g_mouse_grab) {
        if (!(f & SDL_WINDOW_HIDDEN)) SDL_SetWindowRelativeMouseMode(w, g_mouse_grab != 0);     /* a hidden test window has no pointer to take */
        g_mouse_clipped = g_mouse_grab;
        printf("display: mouse %s%c", g_mouse_grab ? "captured for the camera" : "released", 10);
    }
}
/* Test aid (Linux): WT_KBM_SCRIPT="<second>[+<duration>]:<input> ..." pushes synthetic SDL events into the window's queue,
 * so they take the path of real ones (key state, mouse capture, the mouse camera). <input> is a key name of controllers.ini
 * (W, SPACE, LSHIFT, ENTER, MOUSE1..MOUSE5: down at <second>, up after <duration>, default 0.15 s) or M<dx>,<dy> (mouse
 * movement of dx, dy counts every 10 ms for <duration>) or P<x>,<y> (the pointer moved to x, y of the window, in its units,
 * once). Seconds count from the window's creation; while it is set the window counts as focused.
 * Example: "60:MOUSE1 62+2:W 62+2:D 70+1:M20,0 75:ESC 80:P640,300". */
static void kbm_point(int x, int y) {
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = SDL_EVENT_MOUSE_MOTION; e.motion.windowID = SDL_GetWindowID((SDL_Window *)g_hwnd); e.motion.x = (float)x; e.motion.y = (float)y;
    SDL_PushEvent(&e);
}
static void kbm_push(int vk, int down, int dx, int dy) {
    SDL_Event e;
    memset(&e, 0, sizeof e);
    SDL_WindowID wid = SDL_GetWindowID((SDL_Window *)g_hwnd);
    static const int mvk[5] = {VK_LBUTTON, VK_MBUTTON, VK_RBUTTON, VK_XBUTTON1, VK_XBUTTON2};     /* SDL_BUTTON_LEFT .. X2 = 1 .. 5 */
    int b = 0;
    for (int i = 0; i < 5; i++) if (vk == mvk[i]) b = i + 1;
    if (dx || dy) { e.type = SDL_EVENT_MOUSE_MOTION; e.motion.windowID = wid; e.motion.xrel = (float)dx; e.motion.yrel = (float)dy; }
    else if (b) { e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP; e.button.windowID = wid; e.button.button = (Uint8)b; e.button.down = down != 0; e.button.clicks = 1; }
    else { e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP; e.key.windowID = wid; e.key.scancode = vk_scancode(vk); e.key.down = down != 0; }
    SDL_PushEvent(&e);
}
static DWORD WINAPI kbm_script_thread(LPVOID arg) {
    static struct { double at, len; int vk, dx, dy, state, point; char name[16]; } st[512];
    const char *s = arg;
    int n = 0, used;
    while (n < 512) {
        char tok[40];
        if (sscanf(s, " %39s%n", tok, &used) < 1) break;
        s += used;
        double at = 0, len = 0.15;
        char what[16] = "";
        if (sscanf(tok, "%lf+%lf:%15s", &at, &len, what) < 3 && (len = 0.15, sscanf(tok, "%lf:%15s", &at, what) < 2)) { printf("kbm script: bad step %s%c", tok, 10); continue; }
        memset(&st[n], 0, sizeof st[n]);
        st[n].at = at; st[n].len = len; snprintf(st[n].name, sizeof st[n].name, "%s", what);
        if ((what[0] == 'P' || what[0] == 'p') && sscanf(what + 1, "%d,%d", &st[n].dx, &st[n].dy) == 2) st[n].point = 1;
        else if ((what[0] == 'M' || what[0] == 'm') && sscanf(what + 1, "%d,%d", &st[n].dx, &st[n].dy) == 2) { if (!st[n].dx && !st[n].dy) continue; }
        else if (!(st[n].vk = nnpad_key_vk(what)) || (st[n].vk > 6 && vk_scancode(st[n].vk) == SDL_SCANCODE_UNKNOWN)) { printf("kbm script: unknown input %s%c", what, 10); continue; }
        n++;
    }
    printf("kbm script: %d steps%c", n, 10);
    ULONGLONG t0 = GetTickCount64();
    for (int left = n; left; ) {
        double t = (double)(GetTickCount64() - t0) / 1000.0;
        left = 0;
        for (int i = 0; i < n; i++) {
            if (st[i].state == 2) continue;
            left++;
            if (!st[i].state && t >= st[i].at) { st[i].state = 1; printf("kbm script: t=%.2f s %s%c", t, st[i].name, 10); if (st[i].vk) kbm_push(st[i].vk, 1, 0, 0); }
            if (st[i].state == 1 && st[i].point) { kbm_point(st[i].dx, st[i].dy); st[i].state = 2; continue; }
            if (st[i].state == 1 && !st[i].vk) kbm_push(0, 0, st[i].dx, st[i].dy);
            if (st[i].state == 1 && t >= st[i].at + st[i].len) { st[i].state = 2; if (st[i].vk) kbm_push(st[i].vk, 0, 0, 0); }
        }
        fflush(stdout);
        Sleep(10);
    }
    return 0;
}
#endif
