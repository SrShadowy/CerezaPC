/* CerezaPC - nn::account and nn::nifm HLE services
 * Linux First: Pure POSIX, zero <windows.h> leakage.
 * Budget: <= 350 lines. */
#include "nnfs_internal.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define RET(v) (c->x[0] = (uint64_t)(v))

static volatile int32_t g_acc_user_open;

int account_user_is_open(uint64_t lo, uint64_t hi) {
    return g_acc_user_open && lo == 1 && hi == 0;
}

void acc_ListOpenUsers(Ctx *c) {
    int n = g_acc_user_open && (int)A2 > 0;
    wr32(A0, n);
    if (n) {
        wr64(A1, 1);
        wr64(A1 + 8, 0);
    }
    RET(0);
}

static void acc_open_handle(uint64_t h) {
    wr64(h, 1);
    wr64(h + 8, 0);
    wr64(h + 16, 0);
    __atomic_store_n(&g_acc_user_open, 1, __ATOMIC_SEQ_CST);
}

void acc_TryOpenPreselectedUser(Ctx *c) { acc_open_handle(A0); RET(1); }
void acc_GetUserId(Ctx *c) { wr64(A0, 1); wr64(A0 + 8, 0); RET(0); }

void acc_PopOpenUsers(Ctx *c) {
    int program_switched_in(void);
    int n = (int)A2 > 0 && program_switched_in();
    wr32(A0, (uint32_t)n);
    if (n) acc_open_handle(A1);
    RET(0);
}

void acc_OpenUser(Ctx *c) { acc_open_handle(A0); RET(0); }
void acc_ShowUserSelector(Ctx *c) { wr64(A0, 1); wr64(A0 + 8, 0); RET(0); }
void acc_CloseUser(Ctx *c) { (void)c; }

void acc_GetNickname(Ctx *c) {
    static char name[33];
    static volatile int32_t ready = 0;
    if (os_atomic_cmpxchg32(&ready, 0, 1) == 0) {
        const char *env = getenv("WT_NICKNAME");
        char utf8[512] = "";
        if (env && env[0]) snprintf(utf8, sizeof utf8, "%s", env);
        else {
            const char *u = getenv("USER");
            if (!u || !u[0]) u = getenv("LOGNAME");
            if (u && u[0]) snprintf(utf8, sizeof utf8, "%s", u);
            else strcpy(utf8, "Player");
        }
        size_t len = strlen(utf8);
        if (len > 32) {
            len = 32;
            while (len > 0 && ((unsigned char)utf8[len] & 0xc0) == 0x80) len--;
        }
        memcpy(name, utf8, len);
        name[len] = 0;
        __atomic_store_n(&ready, 2, __ATOMIC_SEQ_CST);
    }
    while (ready != 2) os_yield();
    memset((void *)(uintptr_t)A0, 0, 33);
    strcpy((char *)(uintptr_t)A0, name);
    RET(0);
}

#define RESULT_ACCOUNT_NSA_UNAVAILABLE 0x1907cull
void acc_unavailable(Ctx *c) { RET(RESULT_ACCOUNT_NSA_UNAVAILABLE); }
void nifm_false(Ctx *c) { RET(0); }
