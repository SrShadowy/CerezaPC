/*
 * CerezaPC Host Display — Window & Mouse, common part: the mouse camera API (nnhid.c) and the window title, the same on
 * every platform. The window itself: display_win32.c (Windows) or display_sdl_window.c (Linux, macOS).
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

static char g_title[96];
