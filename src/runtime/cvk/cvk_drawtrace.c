/*
 * CerezaPC cvk — reverse-engineering aid: CVK_DRAW_TRACE=1 groups the game's draw calls by the guest call chain that made
 * them (the return address of the NVN call and of the frames above it, through x29) and prints, at the report, the chains
 * that drew the most indices. Used to find the model render path (and from it the model LOD choice). Off: one branch.
 * CVK_DRAW_TRACE=2 also follows the model draw job (f_71011ba620 -> f_7101424144): from the mesh draw's frame, the job's
 * list item (saved x20, frame + 64) and its draw object P = item[0], whose +104 / +108 are the first batch and the
 * number of batches drawn. Each new P and each change of its range is printed (with the time), so a camera that moves
 * shows whether a level change swaps P or rewrites its range.
 * CVK_DRAW_TRACE=3: 20 s after the first model draw, a hardware write breakpoint on P+104 of a P being drawn, on every
 * thread (perf_event_open, PERF_TYPE_BREAKPOINT with sigtrap: the writing thread gets SIGTRAP right after the store).
 * Each write is kept (host function through dladdr, the guest function last entered, its return address, the guest
 * frame chain, the value) and printed from the next draw, outside the signal handler (at most 64).
 * CVK_DRAW_TRACE=4: the same on the LOD mask of view 0 of P's instance: *(*(P+8) + 72) + 12 (f_710142ce6c draws a
 * batch group of level L[4] only when bit L[4] of that word is set).
 * CVK_DRAW_TRACE=5: each new instance once: the forced-level inputs of the selector's caller f_710142b2bc:
 * G = *(*(inst+88)+848), the cap *(inst+108) and the first model value *(*(inst+128)+12).
 * CVK_DRAW_TRACE=6: a write breakpoint on G (manager + 848) from the first model drawn: does the game ever write it.
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <linux/hw_breakpoint.h>
#include <linux/perf_event.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include "cvk_draw.h"

#define CVK_TRACE_DEPTH 8
#define CVK_TRACE_SLOTS 4096
#define CVK_TRACE_MESHES 64          /* distinct (index address, first, count) kept per chain */

typedef struct {
    uint64_t pc[CVK_TRACE_DEPTH];
    long draws, indices;
    int nmesh;
    uint64_t mesh[CVK_TRACE_MESHES];
} Chain;

#define CVK_TRACE_JOB_RET 0x71011ba6bcull    /* return address into the model draw job, in the mesh draw's frame */
#define CVK_TRACE_PS 8192

static struct { uint64_t p; int32_t first, count; } g_ps[CVK_TRACE_PS];
static int g_nps;
static int g_on;                                  /* defined below with the draw table */
static uint64_t g_watch;
static double g_first_ms;
static void arm(uint64_t addr);
static void print_hits(void);

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

/* under g_lock: the draw object of a model draw, reported when new or when its batch range changes */
static void follow_p(uint64_t fp) {
    uint64_t item = *(const uint64_t *)(uintptr_t)(fp + 64);
    if (item < 0x1000) return;
    uint64_t p = *(const uint64_t *)(uintptr_t)item;
    if (p < 0x1000) return;
    int32_t first = *(const int32_t *)(uintptr_t)(p + 104), count = *(const int32_t *)(uintptr_t)(p + 108);
    if (g_on == 6) {
        uint64_t in = *(const uint64_t *)(uintptr_t)(p + 8);
        uint64_t mgr = in > 0x1000 ? *(const uint64_t *)(uintptr_t)(in + 88) : 0;
        if (!g_watch && mgr > 0x1000) arm(mgr + 848);
        print_hits();
        return;
    }
    if (g_on == 5) {
        static uint64_t seen[4096];
        static int nseen;
        uint64_t in = *(const uint64_t *)(uintptr_t)(p + 8);
        for (int i = 0; i < nseen; i++) if (seen[i] == in) return;
        if (nseen == 4096 || in < 0x1000) return;
        seen[nseen++] = in;
        uint64_t mgr = *(const uint64_t *)(uintptr_t)(in + 88), mdl = *(const uint64_t *)(uintptr_t)(in + 128);
        static uint64_t mgr_scanned;
        if (mgr > 0x1000 && mgr != mgr_scanned) {        /* main's .data + .bss: who points at the manager */
            mgr_scanned = mgr;
            for (uint64_t a = 0x7101bd8000ull; a + 8 <= 0x7101bd8000ull + 0x351e000ull; a += 8) {
                if (*(const uint64_t *)(uintptr_t)a == mgr) printf("drawtrace: main+0x%llx holds the manager\n", (unsigned long long)(a - 0x7100000000ull));
            }
        }
        printf("drawtrace: inst %llx mgr %llx G %d cap %d model %llx F %d\n", (unsigned long long)in, (unsigned long long)mgr,
               mgr > 0x1000 ? *(const int32_t *)(uintptr_t)(mgr + 848) : -999, *(const int32_t *)(uintptr_t)(in + 108),
               (unsigned long long)mdl, mdl > 0x1000 ? *(const int32_t *)(uintptr_t)(mdl + 12) : -999);
        return;
    }
    if (g_on >= 3) {
        double t = now_ms();
        if (g_first_ms == 0.0) g_first_ms = t;
        uint64_t inst = *(const uint64_t *)(uintptr_t)(p + 8);
        uint64_t views = inst > 0x1000 ? *(const uint64_t *)(uintptr_t)(inst + 72) : 0;
        if (!g_watch && t - g_first_ms > 20000.0 && (g_on == 3 || views > 0x1000)) {
            if (g_on == 4) printf("drawtrace: instance %llx views %llx mask now %08x\n", (unsigned long long)inst,
                                  (unsigned long long)views, *(const uint32_t *)(uintptr_t)(views + 12));
            arm(g_on == 3 ? p + 104 : views + 12);
        }
        print_hits();
        return;
    }
    for (int i = 0; i < g_nps; i++) {
        if (g_ps[i].p != p) continue;
        if (g_ps[i].first != first || g_ps[i].count != count) {
            printf("drawtrace: %.0f ms P %llx range %d+%d -> %d+%d (item %llx)\n", now_ms(), (unsigned long long)p,
                   g_ps[i].first, g_ps[i].count, first, count, (unsigned long long)item);
            g_ps[i].first = first;
            g_ps[i].count = count;
        }
        return;
    }
    if (g_nps == CVK_TRACE_PS) return;
    g_ps[g_nps].p = p;
    g_ps[g_nps].first = first;
    g_ps[g_nps++].count = count;
    printf("drawtrace: %.0f ms new P %llx range %d+%d mesh %llx (item %llx)\n", now_ms(), (unsigned long long)p, first,
           count, (unsigned long long)*(const uint64_t *)(uintptr_t)(p + 16), (unsigned long long)item);
}

/* ---- mode 3: the write breakpoint */
#define CVK_WATCH_HITS 64
typedef struct { uint64_t rip, fn, lr, chain[4]; int32_t value; long tid; } Hit;
static Hit g_hit[CVK_WATCH_HITS];
static volatile int g_nhit, g_printed;
static uint64_t g_watch;
static double g_first_ms;
Ctx *current_guest_ctx(void);

static void on_trap(int sig, siginfo_t *si, void *uc) {
    (void)sig;
    if (si->si_code != TRAP_PERF) return;
    int i = __atomic_fetch_add(&g_nhit, 1, __ATOMIC_RELAXED);
    if (i >= CVK_WATCH_HITS) return;
    Hit *h = &g_hit[i];
    h->rip = (uint64_t)((ucontext_t *)uc)->uc_mcontext.gregs[REG_RIP];
    h->value = *(volatile int32_t *)(uintptr_t)g_watch;
    h->tid = (long)syscall(SYS_gettid);
    Ctx *c = current_guest_ctx();
    if (!c) return;
    h->fn = c->fn;
    h->lr = c->x[30];
    uint64_t sp = c->x[31], fp = c->x[29];
    for (int k = 0; k < 4 && fp >= sp && fp - sp < (8u << 20) && !(fp & 7); k++) {
        const uint64_t *f = (const uint64_t *)(uintptr_t)fp;
        h->chain[k] = f[1];
        if (f[0] <= fp) break;
        fp = f[0];
    }
}

static void arm(uint64_t addr) {
    struct sigaction sa = {.sa_sigaction = on_trap, .sa_flags = SA_SIGINFO | SA_RESTART};
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTRAP, &sa, NULL);
    g_watch = addr;
    int armed = 0, failed = 0;
    DIR *d = opendir("/proc/self/task");
    for (struct dirent *e; d && (e = readdir(d));) {
        long tid = atol(e->d_name);
        if (tid <= 0) continue;
        struct perf_event_attr a = {.type = PERF_TYPE_BREAKPOINT, .size = sizeof a, .bp_type = HW_BREAKPOINT_W,
                                    .bp_addr = addr, .bp_len = HW_BREAKPOINT_LEN_4, .sample_period = 1,
                                    .exclude_kernel = 1, .exclude_hv = 1, .sigtrap = 1, .remove_on_exec = 1,
                                    .sig_data = addr};
        if (syscall(SYS_perf_event_open, &a, (pid_t)tid, -1, -1, 0) >= 0) armed++; else failed++;
    }
    if (d) closedir(d);
    printf("drawtrace: write breakpoint on %llx armed on %d threads, %d failed\n", (unsigned long long)addr,
           armed, failed);
}

static void print_hits(void) {
    int n = g_nhit < CVK_WATCH_HITS ? g_nhit : CVK_WATCH_HITS;
    for (; g_printed < n; g_printed++) {
        const Hit *h = &g_hit[g_printed];
        Dl_info di;
        const char *sym = dladdr((void *)(uintptr_t)h->rip, &di) && di.dli_sname ? di.dli_sname : "?";
        printf("drawtrace: write #%d tid %ld value %d host %s (+0x%llx) guest fn %llx lr %llx chain %llx %llx %llx %llx\n",
               g_printed, h->tid, h->value, sym, (unsigned long long)(h->rip - (uint64_t)(uintptr_t)di.dli_saddr),
               (unsigned long long)h->fn, (unsigned long long)h->lr, (unsigned long long)h->chain[0],
               (unsigned long long)h->chain[1], (unsigned long long)h->chain[2], (unsigned long long)h->chain[3]);
    }
}

static Chain *g_chain;
static int g_on = -1, g_used, g_full;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

int cvk_drawtrace_on(void) {
    if (g_on < 0) {
        const char *e = getenv("CVK_DRAW_TRACE");
        g_on = e && e[0] >= '1' && e[0] <= '6' ? e[0] - '0' : 0;
        if (g_on) g_chain = calloc(CVK_TRACE_SLOTS, sizeof *g_chain);
        if (g_on && !g_chain) g_on = 0;
    }
    return g_on;
}

/* the return addresses: the NVN call's, then the guest's frame records (fp -> {next fp, return address}) */
static void walk(const Ctx *c, uint64_t pc[CVK_TRACE_DEPTH], uint64_t *job_fp) {
    *job_fp = 0;
    memset(pc, 0, sizeof(uint64_t) * CVK_TRACE_DEPTH);
    pc[0] = c->x[30];
    uint64_t sp = c->x[31], fp = c->x[29];
    for (int i = 1; i < CVK_TRACE_DEPTH; i++) {
        if (fp < sp || fp - sp >= (8u << 20) || (fp & 7)) break;
        const uint64_t *f = (const uint64_t *)(uintptr_t)fp;
        pc[i] = f[1];
        if (f[1] == CVK_TRACE_JOB_RET) *job_fp = fp;
        if (f[0] <= fp) break;
        fp = f[0];
    }
}

void cvk_drawtrace(const Ctx *c, uint32_t count, uint32_t instances, uint64_t index_addr, uint32_t first) {
    uint64_t pc[CVK_TRACE_DEPTH], job_fp;
    walk(c, pc, &job_fp);
    uint64_t h = 0xcbf29ce484222325ull;
    for (int i = 0; i < CVK_TRACE_DEPTH; i++) h = (h ^ pc[i]) * 0x100000001b3ull;
    uint64_t mesh = (index_addr + first) * 0x9e3779b97f4a7c15ull ^ count;
    pthread_mutex_lock(&g_lock);
    if (g_on >= 2 && job_fp) follow_p(job_fp);
    for (int k = 0; k < CVK_TRACE_SLOTS; k++) {
        Chain *e = &g_chain[(h + (uint64_t)k) % CVK_TRACE_SLOTS];
        if (e->draws && memcmp(e->pc, pc, sizeof pc)) continue;
        if (!e->draws) {
            if (g_used == CVK_TRACE_SLOTS - 1) {
                g_full++;
                break;
            }
            memcpy(e->pc, pc, sizeof pc);
            g_used++;
        }
        e->draws++;
        e->indices += (long)count * (long)(instances ? instances : 1);
        int seen = 0;
        for (int m = 0; m < e->nmesh && !seen; m++) seen = e->mesh[m] == mesh;
        if (!seen && e->nmesh < CVK_TRACE_MESHES) e->mesh[e->nmesh++] = mesh;
        break;
    }
    pthread_mutex_unlock(&g_lock);
}

static int by_indices(const void *a, const void *b) {
    long x = ((const Chain *)a)->indices, y = ((const Chain *)b)->indices;
    return x < y ? 1 : x > y ? -1 : 0;
}

void cvk_drawtrace_report(FILE *out) {
    if (g_on <= 0) return;
    qsort(g_chain, CVK_TRACE_SLOTS, sizeof *g_chain, by_indices);
    fprintf(out, "cvk: draw trace: %d call chains (%d draws not kept: table full); the 30 with the most indices:\n", g_used,
            g_full);
    for (int i = 0; i < 30 && g_chain[i].draws; i++) {
        const Chain *e = &g_chain[i];
        fprintf(out, "cvk: draw trace %2d: %ld indices in %ld draws, %d%s meshes |", i, e->indices, e->draws, e->nmesh,
                e->nmesh == CVK_TRACE_MESHES ? "+" : "");
        for (int k = 0; k < CVK_TRACE_DEPTH && e->pc[k]; k++) fprintf(out, " %llx", (unsigned long long)e->pc[k]);
        fprintf(out, "\n");
    }
}
