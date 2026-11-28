/* nn::oe (notifications, focus state, exit requests, desired language), nn::settings, and nn::err.
 * Split out of nnmisc.c to keep each runtime domain self-contained and under the line budget. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "runtime.h"
#include "hostrt.h"
#include "language_pick.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define RET(v) (c->x[0] = (uint64_t)(v))

void os_init_event(uint64_t key, int autoclear);
void os_signal_event(uint64_t key);

#define OE_MSG_FOCUS_STATE_CHANGED 15u
#define OE_MSG_EXIT_REQUEST 4u

static uint8_t g_oe_event[0x40];
static uint32_t g_oe_queue[16];
static int g_oe_count, g_oe_event_ready, g_oe_focus_state = 1, g_oe_focus_mode = 0, g_oe_was_foreground;
static int g_oe_opmode_notify, g_oe_focus_pending, g_oe_focus_recheck;
static int g_oe_exit_locked, g_oe_exit_requested;
static HWND g_oe_window;
static CRITICAL_SECTION g_oe_lock;

static void oe_keep(Ctx *c) { (void)c; }

static void oe_event_setup(void) {
    if (!g_oe_event_ready) {
        os_init_event((uint64_t)(uintptr_t)g_oe_event, 0);
        g_oe_event_ready = 1;
    }
}

static void oe_push(uint32_t message) {
    EnterCriticalSection(&g_oe_lock);
    oe_event_setup();
    if (g_oe_count < 16) g_oe_queue[g_oe_count++] = message;
    os_signal_event((uint64_t)(uintptr_t)g_oe_event);
    LeaveCriticalSection(&g_oe_lock);
}

static void oe_track_focus(void) {
    static int enabled = -1;
    static ULONGLONG last;
    ULONGLONG now = GetTickCount64();
    if (enabled < 0) {
        const char *e = getenv("WT_FOCUS_NOTIFY");
        enabled = !(e && e[0] == '0');
    }
    if (!enabled || (now - last < 30 && !g_oe_focus_recheck)) return;
    last = now;
    g_oe_focus_recheck = 0;

    DWORD pid = 0;
    HWND fg = GetForegroundWindow();
    int ours = fg && GetWindowThreadProcessId(fg, &pid) && pid == GetCurrentProcessId();
    if (ours) { g_oe_was_foreground = 1; g_oe_window = fg; }
    if (!g_oe_was_foreground) return;

    int minimised = g_oe_window && IsIconic(g_oe_window);
    int state = ours ? 1
              : g_oe_focus_mode == 3 ? 1
              : !minimised ? 2
              : g_oe_focus_mode == 1 ? 3 : 1;
    if (state != g_oe_focus_state) {
        g_oe_focus_state = state;
        g_oe_focus_pending = 1;
        trace_printf("     nn::oe: focus state -> %d (%s; handling mode %d)\n", state,
                     state == 1 ? "in focus" : state == 2 ? "not in focus" : "background", g_oe_focus_mode);
    }
    if (g_oe_focus_pending && (g_oe_focus_mode == 1 || g_oe_focus_mode == 2)) {
        g_oe_focus_pending = 0;
        oe_push(OE_MSG_FOCUS_STATE_CHANGED);
    }
}

int oe_exit_request(void) {
    int locked;
    EnterCriticalSection(&g_oe_lock);
    locked = g_oe_exit_locked;
    if (locked) g_oe_exit_requested = 1;
    LeaveCriticalSection(&g_oe_lock);
    if (!locked) return 0;
    trace_printf("     nn::oe: exit requested inside an exit-request handling section: MessageExitRequest posted\n");
    oe_push(OE_MSG_EXIT_REQUEST);
    return 1;
}

static void oe_TryPopNotificationMessage(Ctx *c) {
    uint64_t out = A0;
    int got = 0;
    oe_track_focus();
    EnterCriticalSection(&g_oe_lock);
    if (g_oe_count > 0) {
        if (out) wr32(out, g_oe_queue[0]);
        memmove(g_oe_queue, g_oe_queue + 1, (size_t)(--g_oe_count) * sizeof g_oe_queue[0]);
        got = 1;
        if (g_oe_count == 0 && g_oe_event_ready) os_init_event((uint64_t)(uintptr_t)g_oe_event, 0);
    }
    LeaveCriticalSection(&g_oe_lock);
    RET(got);
}

static void oe_GetCurrentFocusState(Ctx *c) { oe_track_focus(); RET(g_oe_focus_state); }
static void oe_SetFocusHandlingMode(Ctx *c) { g_oe_focus_mode = (int)(uint32_t)A0; g_oe_focus_recheck = 1; oe_track_focus(); }
static void oe_SetOperationModeChangedNotificationEnabled(Ctx *c) { g_oe_opmode_notify = (int)(A0 & 1); }

static uint64_t language_code(uint32_t lang) {
    uint64_t v = 0;
    if (lang < sizeof g_language_codes / sizeof g_language_codes[0])
        memcpy(&v, g_language_codes[lang], strlen(g_language_codes[lang]));
    return v;
}

static void settings_LanguageCode_Make(Ctx *c) { RET(language_code((uint32_t)A0)); }

static void settings_LanguageEqualsCode(Ctx *c) {
    char a[9] = {0}, b[9] = {0};
    uint64_t v = language_code(rd32(A0));
    memcpy(a, &v, 8);
    memcpy(b, (void *)(uintptr_t)A1, 8);
    RET(v != 0 && strcmp(a, b) == 0);
}

static void settings_CodeEqualsLanguage(Ctx *c) {
    uint64_t t = c->x[0];
    c->x[0] = c->x[1];
    c->x[1] = t;
    settings_LanguageEqualsCode(c);
}

static uint64_t desired_language(void) {
    static uint64_t cached;
    if (cached) return cached;
    char name[LOCALE_NAME_MAX_LENGTH * 3] = "", pick[16];
    const char *env = getenv("WT_LANGUAGE");
    wchar_t wname[LOCALE_NAME_MAX_LENGTH] = L"";
    ULONG count = 0, size = 0;
    if (env && env[0]) {
        snprintf(name, sizeof name, "%s", env);
    } else {
        wchar_t list[512];
        size = 512;
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, list, &size) && count > 0)
            wcsncpy(wname, list, LOCALE_NAME_MAX_LENGTH - 1);
        else
            GetUserDefaultLocaleName(wname, LOCALE_NAME_MAX_LENGTH);
        WideCharToMultiByte(CP_UTF8, 0, wname, -1, name, sizeof name, NULL, NULL);
    }
    language_pick(name, pick);
    uint64_t v = 0;
    memcpy(&v, pick, strlen(pick));
    printf("nn::oe::GetDesiredLanguage: Windows display language \"%s\" -> \"%s\"\n", name, pick);
    cached = v;
    return v;
}

static void oe_GetDesiredLanguage(Ctx *c) { RET(desired_language()); }

static void err_dialog(unsigned category, unsigned number) {
    const char *off = getenv("WT_ERROR_DIALOG");
    char text[160];
    if ((off && off[0] == '0') || getenv("WT_SEQ") || getenv("WT_PLAY") || getenv("WT_PRESS") || getenv("WT_SCRIPT")) return;
    snprintf(text, sizeof text, "Error Code: %04u-%04u\n\nAn error has occurred.", category, number);
    MessageBoxA(NULL, text, "Error", MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_TASKMODAL);
}

static void err_ShowErrorResult(Ctx *c) {
    uint32_t r = (uint32_t)A0;
    err_dialog(2000 + (r & 0x1ff), (r >> 9) & 0x1fff);
    printf("nn::err::ShowError: result 0x%x (module %u, description %u), caller 0x%llx\n",
           r, r & 0x1ff, (r >> 9) & 0x1fff, (unsigned long long)c->x[30] - 4);
    trace_printf("     nn::err::ShowError result 0x%x (module %u, description %u)\n", r, r & 0x1ff, (r >> 9) & 0x1fff);
}

#define OE(n) "_ZN2nn2oe" n

static const ImportDef oe_replace_imports[] = {
    {OE("25TryPopNotificationMessageEPj"), oe_TryPopNotificationMessage},
    {OE("20GetCurrentFocusStateEv"), oe_GetCurrentFocusState},
    {OE("20SetFocusHandlingModeENS0_17FocusHandlingModeE"), oe_SetFocusHandlingMode},
    {OE("42SetOperationModeChangedNotificationEnabledEb"), oe_SetOperationModeChangedNotificationEnabled},
    {OE("18GetDesiredLanguageEv"), oe_GetDesiredLanguage},
    {"_ZN2nn8settingseqERKNS0_12LanguageCodeERKNS0_8LanguageE", settings_CodeEqualsLanguage},
};

static const ImportDef oe_fill_imports[] = {
    {OE("15SetCpuBoostModeENS0_12CpuBoostModeE"), oe_keep},
    {"_ZN2nn8settings12LanguageCode4MakeENS0_8LanguageE", settings_LanguageCode_Make},
    {"_ZN2nn3err9ShowErrorENS_6ResultE", err_ShowErrorResult},
};

void register_oe_imports(void) {
    InitializeCriticalSection(&g_oe_lock);
    int nrep = (int)(sizeof oe_replace_imports / sizeof oe_replace_imports[0]);
    register_imports(oe_replace_imports, nrep);
    for (int i = 0; i < nrep; i++)
        if (!import_data(oe_replace_imports[i].name))
            printf("nnoe: \"%s\" is not an import of the game (typo?)\n", oe_replace_imports[i].name);

    int nfill = (int)(sizeof oe_fill_imports / sizeof oe_fill_imports[0]);
    for (int i = 0; i < nfill; i++) {
        if (!import_data(oe_fill_imports[i].name)) {
            printf("nnoe: \"%s\" is not an import of the game (typo?)\n", oe_fill_imports[i].name);
            continue;
        }
        if (!import_lookup(oe_fill_imports[i].name)) register_imports(&oe_fill_imports[i], 1);
    }
}
