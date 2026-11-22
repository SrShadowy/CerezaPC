/* CerezaPC: Input Subsystem Hooks & Button Rebinding (Linux First) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hooks_common.h"
#include "hooks_input.h"
#include "hooks_debug.h"
#include "rebind.h"

#define GUEST_PAD_COPY_1 0x7104d8f338ull
#define GUEST_PAD_COPY_2 0x7104d8f418ull
#define GUEST_PAD_COPY_3 0x7104d8f5d8ull
#define GUEST_MENU_PAD   0x7104d8f4f8ull
#define GUEST_PAD_FLAGS  0x710249c388ull
#define PAD_STRIDE       0x38ull

DLLEXPORT uint8_t game_rebind[2][16];
DLLEXPORT uint8_t game_rebind_on[2];
DLLEXPORT volatile int game_rebind_live;

static inline int rebind_of(int ch) {
    return game_rebind_live && game_rebind_on[ch != 0];
}

static const uint8_t *rebind_cur(Ctx *c) {
    f_7100987cb0(c);
    int ch = ((uint32_t)c->x[0] == 1);
    return rebind_of(ch) ? game_rebind[ch] : NULL;
}

void h_rebind_pads(Ctx *c) {
    static const struct { uint64_t at; int n; } copies[] = {
        {GUEST_PAD_COPY_1, 4},
        {GUEST_PAD_COPY_2, 4},
        {GUEST_PAD_COPY_3, 1}
    };

    hooks_debug_tick(c);

    if (!game_rebind_live || !(game_rebind_on[0] | game_rebind_on[1])) {
        return;
    }

    const uint8_t *r = rebind_cur(c);
    if (!r) {
        return;
    }

    static int log_on = -1;
    static uint32_t last_word;
    if (log_on < 0) {
        log_on = getenv("WT_REBIND_LOG") != NULL;
    }
    uint32_t w = rd32(copies[0].at);
    if (log_on && w != last_word) {
        last_word = w;
        printf("rebind: pad %05x -> game %05x\n", w, rb_to_game(r, w));
        fflush(stdout);
    }

    for (int i = 0; i < 3; i++) {
        for (int p = 0; p < copies[i].n; p++) {
            uint64_t addr = copies[i].at + PAD_STRIDE * (uint64_t)p;
            for (int k = 0; k < 4; k++) {
                uint32_t val = rd32(addr + (uint64_t)k * 4);
                wr32(addr + (uint64_t)k * 4, rb_to_game(r, val));
            }
        }
    }
}

void h_rebind_menu_pads(Ctx *c) {
    f_710095f464(c);
    hooks_debug_pad_menu();

    if (!game_rebind_live || !(game_rebind_on[0] | game_rebind_on[1])) {
        return;
    }

    uint64_t fp = rd64(GUEST_PAD_FLAGS);
    uint8_t b = rd8(fp + 0x12);
    uint16_t h = rd16(fp + 0x16);
    if ((b & 0x20) || (h & 0x2008)) {
        return;
    }

    const uint8_t *r = rebind_cur(c);
    if (!r) {
        return;
    }

    for (int p = 0; p < 4; p++) {
        uint64_t addr = GUEST_MENU_PAD + PAD_STRIDE * (uint64_t)p;
        for (int k = 0; k < 4; k++) {
            uint32_t val = rd32(addr + (uint64_t)k * 4);
            val = (val & ~0x300u) | (rb_to_game(r, val) & 0x300u);
            wr32(addr + (uint64_t)k * 4, val);
        }
    }
}

void h_prompt_number(Ctx *c) {
    int ch = ((uint32_t)c->x[0] == 1);
    f_7100b22cc0(c);
    if (rebind_of(ch)) {
        c->x[0] = (uint32_t)rb_number(game_rebind[ch], (int)(uint32_t)c->x[0]);
    }
}

void h_action_mask(Ctx *c) {
    int ch = ((uint32_t)c->x[0] == 1);
    f_7100b22ee0(c);
    if (rebind_of(ch)) {
        c->x[0] = rb_to_pad(game_rebind[ch], (uint32_t)c->x[0]);
    }
}

void h_control_type(Ctx *c) {
    int ch = ((uint32_t)c->x[1] == 1);
    f_7100b31b60(c);
    if (game_rebind_on[ch]) {
        c->x[0] = 0;
    }
}

void h_text_symbol(Ctx *c) {
    static const uint16_t *const tag[16] = {
        (const uint16_t *)u"[BTN:A ]",
        (const uint16_t *)u"[BTN:B ]",
        (const uint16_t *)u"[BTN:X ]",
        (const uint16_t *)u"[BTN:Y ]",
        (const uint16_t *)u"[BTN:L3 ]",
        (const uint16_t *)u"[BTN:R3 ]",
        (const uint16_t *)u"[BTN:L1 ]",
        (const uint16_t *)u"[BTN:R1 ]",
        (const uint16_t *)u"[BTN:L2 ]",
        (const uint16_t *)u"[BTN:R2 ]",
        (const uint16_t *)u"[BTN:START ]",
        (const uint16_t *)u"[BTN:SELECT ]",
        (const uint16_t *)u"[BTN:DP_L ]",
        (const uint16_t *)u"[BTN:DP_U ]",
        (const uint16_t *)u"[BTN:DP_R ]",
        (const uint16_t *)u"[BTN:DP_D ]"
    };

    uint64_t text = c->x[0];
    const uint8_t *r = text ? rebind_cur(c) : NULL;
    c->x[0] = text;

    for (int b = 0; r && b < 16; b++) {
        const uint16_t *name = tag[b];
        const uint16_t *t = (const uint16_t *)(uintptr_t)text;
        int i = 1;
        while (name[i] != ']' && t[i] == name[i]) {
            i++;
        }
        if (name[i] == ']' && (t[i] == ']' || t[i] == '>')) {
            c->x[0] = (uint64_t)(uintptr_t)tag[r[b]];
            break;
        }
    }

    f_7100c0f960(c);
}
