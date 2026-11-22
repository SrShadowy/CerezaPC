/* CerezaPC: Options Screen & PC Settings Tab Hooks (Linux First) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hooks_common.h"
#include "hooks_ui.h"

#define OPTX         0x7105a00000ull
#define OPT_SLOT(i)  (OPTX + 0x900 + 0xc0ull * (uint64_t)(i))
#define OPT_LIST(k)  (OPTX + 0xc00 + 0x80ull * (uint64_t)(k))
#define OPT_PC_LABEL 0x1a9a646fu

DLLEXPORT volatile int game_opt_five;

static struct {
    int at;
    uint32_t cursor[2];
} opt_state[4];

static int opt_slot(uint64_t strip) {
    for (int i = 0; game_opt_five && i < 4; i++) {
        if (rd64(OPT_SLOT(i)) == strip) return i;
    }
    return -1;
}

void h_ui_file(Ctx *c) {
    static _Alignas(16) uint8_t five[0x121c + 8 * 0x1b4 + 8 * 8];
    static const uint32_t head[6] = {7, 7, 5, 0x30, 0x10a4, 0x10dc};
    static const float x[8] = {0, -415, 455, -300, -140, 20, 180, 340};
    uint32_t number = (uint32_t)c->x[1];
    f_7100c0f6d0(c);
    const uint8_t *file = (const uint8_t *)(uintptr_t)c->x[0];
    if (!game_opt_five || number != 0x11 || !file || memcmp(file, head, sizeof(head))) return;
    uint64_t h = 0xcbf29ce484222325ull;
    for (int i = 0; i < 0x121c; i++) h = (h ^ file[i]) * 0x100000001b3ull;
    if (h != 0x4d453533ae09e664ull) {
        static int told;
        if (!told++) printf("options tabs: option0011.uid unexpected layout hash\n");
        return;
    }
    if (game_opt_five == 1) {
        uint8_t *el = five + 0x121c;
        uint32_t *map = (uint32_t *)(el + 8 * 0x1b4);
        memcpy(five, file, 0x121c);
        memcpy(el, file + 0x30, 7 * 0x1b4);
        memcpy(el + 7 * 0x1b4, file + 0x30 + 6 * 0x1b4, 0x1b4);
        *(uint32_t *)(el + 7 * 0x1b4 + 0x48) = 7;
        for (int i = 1; i < 8; i++) memcpy(el + i * 0x1b4, &x[i], 4);
        for (uint32_t i = 0; i < 7; i++) {
            map[2 * i] = i + 1;
            map[2 * i + 1] = i + 1;
        }
        map[14] = 0x63; map[15] = 0;
        ((uint32_t *)five)[0] = ((uint32_t *)five)[1] = 8;
        ((uint32_t *)five)[3] = 0x121c;
        ((uint32_t *)five)[4] = 0x121c + 8 * 0x1b4;
        game_opt_five = 2;
    }
    c->x[0] = (uint64_t)(uintptr_t)five;
}

void h_tabs_ctor(Ctx *c) {
    uint64_t strip = c->x[0];
    f_7100aa4c64(c);
    for (int i = 0; game_opt_five && i < 4; i++) {
        if (!rd64(OPT_SLOT(i))) {
            uint64_t tab = OPT_SLOT(i) + 0x10;
            c->x[0] = tab;
            f_7100b27ea4(c);
            memcpy((void *)(uintptr_t)(tab + 0x38), (const void *)(uintptr_t)(strip + 0xa0 + 0x38), 0xb0 - 0x38);
            wr64(tab, rd64(strip + 0xa0));
            wr64(OPT_SLOT(i), strip);
            memset(&opt_state[i], 0, sizeof(opt_state[i]));
            break;
        }
    }
    c->x[0] = strip;
}

static void opt_unlink(uint64_t node) {
    uint64_t list = rd64(node + 0x10);
    if (!list) return;
    wr64(rd64(node) + 0x10, rd64(node + 8));
    wr64(rd64(node + 8) + 8, rd64(node));
    wr64(node, 0); wr64(node + 8, 0); wr64(node + 0x10, 0);
    wr32(list + 0x18, rd32(list + 0x18) - 1);
}

void h_tabs_dtor(Ctx *c) {
    uint64_t strip = c->x[0];
    int s = opt_slot(strip);
    if (s >= 0) {
        uint64_t tab = OPT_SLOT(s) + 0x10;
        wr64(tab + 0x70, rd64(0x71024aa2d0ull) + 0x10);
        opt_unlink(tab + 0x80);
        wr64(tab + 0x48, rd64(0x71024aa2d8ull) + 0x10);
        opt_unlink(tab + 0x58);
        c->x[0] = tab;
        f_7100b2866c(c);
        wr64(OPT_SLOT(s), 0);
        c->x[0] = strip;
    }
    f_7100aa4de4(c);
}

void h_tabs_select(Ctx *c) {
    uint64_t strip = c->x[0];
    uint64_t screen = strip - 0x1d0;
    uint64_t cursor = screen + 0x40e0 + 4 * 3;
    int to = (int)(uint32_t)c->x[1];
    int at_once = ((uint32_t)c->x[2] != 0);
    int s = (game_opt_five == 2) ? opt_slot(strip) : -1;
    if (s < 0 || to < 0 || to > 3) {
        f_7100aa5718(c);
        return;
    }
    int was = opt_state[s].at;
    int step = (to - (was == 4 ? 3 : was)) & 3;
    int at = at_once ? to : (step == 1 ? (was + 1) % 5 : (step == 3 ? (was + 4) % 5 : to));
    if (at_once) {
        opt_state[s].cursor[0] = opt_state[s].cursor[1] = 0;
    } else if (was >= 3 && at != was) {
        opt_state[s].cursor[was - 3] = rd32(cursor);
    }
    if (!at_once && at >= 3 && at != was) {
        wr32(cursor, opt_state[s].cursor[at - 3]);
    }
    opt_state[s].at = at;
    wr32(screen + 0x40c8, at == 4 ? 3 : (uint32_t)at);
    c->x[1] = (uint32_t)at;
    f_7100aa5718(c);

    uint64_t tab = OPT_SLOT(s) + 0x10;
    c->x[0] = tab;
    c->x[1] = OPT_PC_LABEL;
    c->x[2] = 1;
    f_7100aa6148(c);

    if ((rd32(tab + 0xa0) & 1) != (uint32_t)(at == 4)) {
        c->x[0] = tab + 8;
        c->x[1] = (at == 4) ? 4 : 5;
        c->x[2] = at_once ? 6 : 0;
        c->v[0].d[0] = c->v[0].d[1] = 0;
        c->v[0].f[0] = -1.0f;
        f_7100c1525c(c);
        wr32(tab + 0xa0, rd32(tab + 0xa0) ^ 1);
    }
}

void h_options_list(Ctx *c) {
    if (game_opt_five == 2) {
        int s = opt_slot(c->x[0] + 0x1d0);
        const uint32_t *list = (const uint32_t *)(uintptr_t)OPT_LIST(s < 0 ? 0 : (opt_state[s].at == 4 ? 2 : 1));
        memcpy((void *)(uintptr_t)OPTX, list + 1, 4 * list[0]);
        wr32(OPTX + 0xffc, list[0]);
    }
    f_7100a32390(c);
}
