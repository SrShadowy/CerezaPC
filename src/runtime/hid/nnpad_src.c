/* Pad source name/parsing, SDL source reading, and built-in default button mappings. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nnpad_internal.h"

static const char *const g_gpbtn[] = {
    "south", "east", "west", "north", "back", "guide", "start", "leftstick", "rightstick",
    "leftshoulder", "rightshoulder", "dpup", "dpdown", "dpleft", "dpright", "misc1",
    "rightpaddle1", "leftpaddle1", "rightpaddle2", "leftpaddle2", "touchpad",
    "misc2", "misc3", "misc4", "misc5", "misc6"
};
static const char *const g_gpax[6] = {"leftx", "lefty", "rightx", "righty", "lefttrigger", "righttrigger"};

Src nnpad_src_mk(int kind, int idx, int raw) {
    Src s;
    s.kind = (unsigned char)kind;
    s.raw = (unsigned char)raw;
    s.idx = (short)idx;
    return s;
}

void nnpad_src_name(Src s, char *o, size_t n) {
    static const char *const dir[4] = {"up", "right", "down", "left"};
    o[0] = 0;
    if (s.kind == SK_NONE) {
        snprintf(o, n, "none");
    } else if (!s.raw && s.kind == SK_BTN) {
        const char *nm = (s.idx >= 0 && s.idx < (int)(sizeof g_gpbtn / sizeof g_gpbtn[0])) ? g_gpbtn[s.idx] : "?";
        snprintf(o, n, "%s", nm);
    } else if (!s.raw) {
        const char *ax = (s.idx >= 0 && s.idx < 6) ? g_gpax[s.idx] : "?";
        const char *sg = s.kind == SK_AXP ? (s.idx >= 4 ? "" : "+") : s.kind == SK_AXN ? "-" : "";
        snprintf(o, n, "%s%s", ax, sg);
    } else if (s.kind == SK_BTN) {
        snprintf(o, n, "button%d", s.idx);
    } else if (s.kind == SK_HAT) {
        int d = 0;
        while (d < 3 && !((s.idx & 15) >> d & 1)) d++;
        snprintf(o, n, "hat%d%s", s.idx >> 4, dir[d]);
    } else {
        snprintf(o, n, "axis%d%s", s.idx, s.kind == SK_AXP ? "+" : s.kind == SK_AXN ? "-" : "");
    }
}

int nnpad_src_parse(const char *t, Src *s) {
    char b[48];
    size_t n;
    memset(s, 0, sizeof *s);
    while (*t == ' ' || *t == '\t') t++;
    snprintf(b, sizeof b, "%s", t);
    n = strlen(b);
    while (n && (b[n - 1] == ' ' || b[n - 1] == '\t' || b[n - 1] == '\r' || b[n - 1] == '\n')) b[--n] = 0;
    if (!_stricmp(b, "none") || !b[0]) return 1;
    for (int i = 0; i < (int)(sizeof g_gpbtn / sizeof g_gpbtn[0]); i++)
        if (!_stricmp(b, g_gpbtn[i])) { s->kind = SK_BTN; s->idx = (short)i; return 1; }
    for (int i = 0; i < 6; i++) {
        size_t l = strlen(g_gpax[i]);
        if (_strnicmp(b, g_gpax[i], l)) continue;
        if (!b[l]) { s->kind = i >= 4 ? SK_AXP : SK_AXF; s->idx = (short)i; return 1; }
        if (!b[l + 1] && (b[l] == '+' || b[l] == '-')) { s->kind = b[l] == '+' ? SK_AXP : SK_AXN; s->idx = (short)i; return 1; }
    }
    s->raw = 1;
    if (!_strnicmp(b, "button", 6) && b[6] >= '0' && b[6] <= '9') { s->kind = SK_BTN; s->idx = (short)atoi(b + 6); return 1; }
    if (!_strnicmp(b, "axis", 4) && b[4] >= '0' && b[4] <= '9') {
        char *e;
        int i = (int)strtol(b + 4, &e, 10);
        s->idx = (short)i;
        s->kind = *e == '+' ? SK_AXP : *e == '-' ? SK_AXN : SK_AXF;
        return !*e || ((*e == '+' || *e == '-') && !e[1]);
    }
    if (!_strnicmp(b, "hat", 3) && b[3] >= '0' && b[3] <= '9') {
        char *e;
        int h = (int)strtol(b + 3, &e, 10);
        static const char *const dir[4] = {"up", "right", "down", "left"};
        for (int d = 0; d < 4; d++)
            if (!_stricmp(e, dir[d])) { s->kind = SK_HAT; s->idx = (short)(h << 4 | 1 << d); return 1; }
    }
    memset(s, 0, sizeof *s);
    return 0;
}

float nnpad_src_val(const Dev *d, Src s) {
    int rawdev = s.raw || !d->gp;
    switch (s.kind) {
    case SK_BTN: return rawdev ? SDL_GetJoystickButton(d->js, s.idx) : SDL_GetGamepadButton(d->gp, (SDL_GamepadButton)s.idx);
    case SK_HAT: return (SDL_GetJoystickHat(d->js, s.idx >> 4) & (s.idx & 15)) != 0;
    case SK_AXP: case SK_AXN: case SK_AXF: {
        Sint16 r = rawdev ? SDL_GetJoystickAxis(d->js, s.idx) : SDL_GetGamepadAxis(d->gp, (SDL_GamepadAxis)s.idx);
        float v = r >= 0 ? r / 32767.0f : r / 32768.0f;
        return s.kind == SK_AXP ? (v > 0 ? v : 0) : s.kind == SK_AXN ? (v < 0 ? -v : 0) : v;
    }
    }
    return 0;
}

int nnpad_def_map(const Dev *d, int labels, int b, Src *o) {
    int n = 0;
    if (d->gp) {
        static const int face[4] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH};
        static const int pos[4] = {1, 0, 3, 2};
        for (int i = 0; i < 4; i++) {
            int target = pos[i];
            if (labels) {
                SDL_GamepadButtonLabel l = SDL_GetGamepadButtonLabel(d->gp, (SDL_GamepadButton)face[i]);
                target = l == SDL_GAMEPAD_BUTTON_LABEL_A || l == SDL_GAMEPAD_BUTTON_LABEL_CROSS ? 0
                       : l == SDL_GAMEPAD_BUTTON_LABEL_B || l == SDL_GAMEPAD_BUTTON_LABEL_CIRCLE ? 1
                       : l == SDL_GAMEPAD_BUTTON_LABEL_X || l == SDL_GAMEPAD_BUTTON_LABEL_SQUARE ? 2
                       : l == SDL_GAMEPAD_BUTTON_LABEL_Y || l == SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE ? 3 : pos[i];
            }
            if (target == b) o[n++] = nnpad_src_mk(SK_BTN, face[i], 0);
        }
        static const int gp_map[12][3] = {
            {4, SK_BTN, SDL_GAMEPAD_BUTTON_LEFT_STICK}, {5, SK_BTN, SDL_GAMEPAD_BUTTON_RIGHT_STICK},
            {6, SK_BTN, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER}, {7, SK_BTN, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
            {8, SK_AXP, SDL_GAMEPAD_AXIS_LEFT_TRIGGER}, {9, SK_AXP, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER},
            {10, SK_BTN, SDL_GAMEPAD_BUTTON_START}, {11, SK_BTN, SDL_GAMEPAD_BUTTON_BACK},
            {12, SK_BTN, SDL_GAMEPAD_BUTTON_DPAD_LEFT}, {13, SK_BTN, SDL_GAMEPAD_BUTTON_DPAD_UP},
            {14, SK_BTN, SDL_GAMEPAD_BUTTON_DPAD_RIGHT}, {15, SK_BTN, SDL_GAMEPAD_BUTTON_DPAD_DOWN}
        };
        for (int i = 0; i < 12; i++) if (gp_map[i][0] == b) o[n++] = nnpad_src_mk(gp_map[i][1], gp_map[i][2], 0);
        return n;
    }
    static const signed char btn[12] = {1, 0, 3, 2, 6, 7, 8, 9, 11, 10, 4, 5};
    for (int k = 0; k < 12; k++) if (btn[k] == b) o[n++] = nnpad_src_mk(SK_BTN, k, 1);
    if (b >= 12) o[n++] = nnpad_src_mk(SK_HAT, b == 12 ? 8 : b == 13 ? 1 : b == 14 ? 2 : 4, 1);
    return n;
}
