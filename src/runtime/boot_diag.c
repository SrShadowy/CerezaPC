/* CerezaPC: Boot Diagnostics and Host Stack Profiler */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "runtime.h"
#include "hostrt.h"
#include "boot_diag.h"

extern uint64_t g_main_stack_base, g_main_stack_size;
int guest_thread_count(void);
void dump_guest_threads(FILE *out);
void icall_dump(FILE *out, uint64_t main_ctx);
uint64_t icall_first_x0(uint64_t target);

#define PROF_MAX 8192
static struct { uint64_t callee, caller; unsigned n; } g_prof[PROF_MAX];
static int g_prof_used;
static HANDLE g_prof_target;
static Ctx *g_prof_ctx;

static DWORD WINAPI profiler(LPVOID arg) {
    (void)arg;
    int start = 0, dur = 0;
    char mode = 's';
    const char *env = getenv("WT_PROF");
    if (!env || sscanf(env, "%d,%d,%c", &start, &dur, &mode) < 2 || dur <= 0) return 0;
    Sleep((DWORD)start * 1000);
    ULONGLONG end = GetTickCount64() + (ULONGLONG)dur * 1000;
    unsigned samples = 0;
    if (mode == 'f' && g_prof_ctx) {
        while (GetTickCount64() < end) {
            for (int r = 0; r < 4096; r++) {
                uint64_t callee = g_prof_ctx->fn, caller = g_prof_ctx->x[30];
                unsigned h = (unsigned)((callee >> 2) * 2654435761u) % PROF_MAX;
                while (g_prof[h].callee && g_prof[h].callee != callee) h = (h + 1) % PROF_MAX;
                if (!g_prof[h].callee) {
                    if (g_prof_used >= PROF_MAX - 16) continue;
                    g_prof[h].callee = callee; g_prof[h].caller = caller; g_prof_used++;
                }
                g_prof[h].n++;
                samples++;
            }
        }
        printf("\n[prof] %u reads of main thread current function\n", samples);
        for (int j = 0; j < PROF_MAX; j++) {
            if (g_prof[j].callee) {
                printf("[prof] f_%llx lr %llx: %u\n", (unsigned long long)g_prof[j].callee, (unsigned long long)g_prof[j].caller, g_prof[j].n);
            }
        }
        return 0;
    }
    while (GetTickCount64() < end) {
        CONTEXT ctx;
        uint64_t chain[64];
        int k = 0;
        memset(&ctx, 0, sizeof ctx);
        ctx.ContextFlags = CONTEXT_FULL;
        SuspendThread(g_prof_target);
        GetThreadContext(g_prof_target, &ctx);
        for (int depth = 0; depth < 400 && k < 64; depth++) {
            uint64_t g = guest_function_of(ctx.Rip);
            if (g && (k == 0 || chain[k - 1] != g)) chain[k++] = g;
            DWORD64 base;
            RUNTIME_FUNCTION *rf = RtlLookupFunctionEntry(ctx.Rip, &base, NULL);
            if (!rf) break;
            void *hd; DWORD64 est;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, ctx.Rip, rf, &ctx, &hd, &est, NULL);
            if (!ctx.Rip) break;
        }
        ResumeThread(g_prof_target);
        samples++;
        for (int i = 0; i < k; i++) {
            uint64_t callee = chain[i], caller = i + 1 < k ? chain[i + 1] : 0;
            int j;
            for (j = 0; j < g_prof_used; j++) if (g_prof[j].callee == callee && g_prof[j].caller == caller) break;
            if (j == g_prof_used) {
                if (g_prof_used == PROF_MAX) continue;
                g_prof[g_prof_used].callee = callee; g_prof[g_prof_used].caller = caller; g_prof_used++;
            }
            g_prof[j].n++;
        }
        for (ULONGLONG t0 = GetTickCount64(); GetTickCount64() - t0 < 1;) YieldProcessor();
    }
    printf("\n[prof] %u samples of the main thread\n", samples);
    for (int j = 0; j < g_prof_used; j++) {
        printf("[prof] f_%llx <- f_%llx: %u\n", (unsigned long long)g_prof[j].callee, (unsigned long long)g_prof[j].caller, g_prof[j].n);
    }
    return 0;
}

#ifdef __linux__
#include "lprof.c"
#endif
#include "prof15.c"

void boot_prof_start(HANDLE t, Ctx *main_ctx) {
    g_prof_ctx = main_ctx;
    if (getenv("WT_PROF")) {
        g_prof_target = t;
        CloseHandle(CreateThread(NULL, 0, profiler, NULL, 0, NULL));
    }
    prof15_start();
#ifdef __linux__
    lprof_start();
#endif
}

void main_stack_report(void) {
    if (!g_main_stack_base) return;
    const uint64_t *p = (const uint64_t *)(uintptr_t)g_main_stack_base, *e = p + g_main_stack_size / 8;
    while (p < e && !*p) p++;
    MEMORY_BASIC_INFORMATION lo, hi;
    VirtualQuery((void *)(uintptr_t)(g_main_stack_base - 0x1000), &lo, sizeof lo);
    VirtualQuery((void *)(uintptr_t)(g_main_stack_base + g_main_stack_size), &hi, sizeof hi);
    printf("main guest stack: 0x%llx bytes at %llx, deepest use 0x%llx bytes (%.1f%%); page below: %s, page above: %s\n",
           (unsigned long long)g_main_stack_size, (unsigned long long)g_main_stack_base,
           (unsigned long long)((const uint8_t *)e - (const uint8_t *)p),
           100.0 * (double)((const uint8_t *)e - (const uint8_t *)p) / (double)g_main_stack_size,
           lo.State == MEM_RESERVE ? "no access" : "ACCESSIBLE", hi.State == MEM_RESERVE ? "no access" : "ACCESSIBLE");
}

static void sample_main_thread(HANDLE t, Ctx *g_main_ctx) {
    printf("main thread: last function f_%llx  lr=%llx  %s%s (from %llx)\n",
           (unsigned long long)g_main_ctx->fn, (unsigned long long)g_main_ctx->x[30],
           g_main_ctx->in_import ? "in " : "", g_main_ctx->in_import ? g_main_ctx->in_import : "guest code",
           (unsigned long long)g_main_ctx->import_from);
    for (int i = 19; i < 29; i++) printf("  x%d %016llx%s", i, (unsigned long long)g_main_ctx->x[i], i % 3 == 0 ? "\n" : "");
    printf("\n");
    for (int s = 0; s < 3; s++) {
        Sleep(50);
        CONTEXT ctx;
        memset(&ctx, 0, sizeof ctx);
        ctx.ContextFlags = CONTEXT_FULL;
        SuspendThread(t);
        GetThreadContext(t, &ctx);
        printf("  host rip sample %d: rip=%p -> f_%llx |", s, (void *)ctx.Rip, (unsigned long long)guest_function_of(ctx.Rip));
        uint64_t last = 0;
        for (int depth = 0, shown = 0; depth < 200 && shown < 12; depth++) {
            uint64_t g = guest_function_of(ctx.Rip);
            if (g && g != last) { printf(" f_%llx", (unsigned long long)g); shown++; last = g; }
            else if (!g && depth == 0) printf(" [host %p]", (void *)ctx.Rip);
            DWORD64 base;
            RUNTIME_FUNCTION *rf = RtlLookupFunctionEntry(ctx.Rip, &base, NULL);
            if (!rf) break;
            void *hd; DWORD64 est;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, ctx.Rip, rf, &ctx, &hd, &est, NULL);
            if (!ctx.Rip) break;
        }
        printf("\n");
        ResumeThread(t);
    }
    for (int s = 0; s < 8; s++) {
        Sleep(37);
        printf("  sample %d: f_%llx lr=%llx x0=%llx x1=%llx x8=%llx x9=%llx x11=%llx x12=%llx\n", s,
               (unsigned long long)g_main_ctx->fn, (unsigned long long)g_main_ctx->x[30],
               (unsigned long long)g_main_ctx->x[0], (unsigned long long)g_main_ctx->x[1],
               (unsigned long long)g_main_ctx->x[8], (unsigned long long)g_main_ctx->x[9],
               (unsigned long long)g_main_ctx->x[11], (unsigned long long)g_main_ctx->x[12]);
    }
}

static void trace_chain(void) {
    const char *chain_env = getenv("WT_CHAIN");
    if (!chain_env) return;
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", chain_env);
    for (char *spec = strtok(buf, ";"); spec; spec = strtok(NULL, ";")) {
        char *colon = strchr(spec, ':');
        uint64_t p = icall_first_x0(strtoull(spec, NULL, 16));
        printf("[chain] %s: x0=%llx\n", spec, (unsigned long long)p);
        for (char *o = colon ? colon + 1 : NULL; p; o = o ? strchr(o, ',') : NULL) {
            MEMORY_BASIC_INFORMATION mi;
            if (!VirtualQuery((void *)(uintptr_t)p, &mi, sizeof mi) || mi.State != MEM_COMMIT) {
                printf("[chain]   %llx not mapped\n", (unsigned long long)p);
                break;
            }
            printf("[chain]   %llx:", (unsigned long long)p);
            for (int w = 0; w < 0x130; w += 8) printf("%s%016llx", w % 0x40 ? " " : "\n[chain]     ", (unsigned long long)rd64(p + w));
            printf("\n");
            if (!o) break;
            if (*o == ',') o++;
            uint64_t off = strtoull(o, NULL, 16);
            p = rd64(p + off);
            printf("[chain]   [+%llx] = %llx\n", (unsigned long long)off, (unsigned long long)p);
        }
    }
}

void boot_timeout_diag(HANDLE t, int seconds, Ctx *g_main_ctx) {
    printf("\nstill running after %d s with %d guest thread(s) started: stopping here.\n", seconds, guest_thread_count());
    trace_printf("=== stopped by the time limit after %d s\n", seconds);
    main_stack_report();
    if (g_main_ctx) sample_main_thread(t, g_main_ctx);
    dump_guest_threads(stdout);
    icall_dump(stdout, (uint64_t)(uintptr_t)g_main_ctx);
    trace_chain();
    report_and_exit(0);
}
