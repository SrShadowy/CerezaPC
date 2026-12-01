/* Host crash reporter, POSIX (Linux, macOS): signal handler on its own stack, and on Linux the SIGUSR1 dump of every
 * thread's guest stack. Windows: hostrt_crash_win.c. Split out of the old hostrt.c; see docs/hostrt-modules.md. */
#ifndef _WIN32
#include <stdio.h>
#include <stdlib.h>
#include "plat.h"
#include "runtime.h"
#include "hostrt.h"
#include "hostrt_internal.h"

#include <execinfo.h>
#include <signal.h>
#include <dlfcn.h>
/* Linux: the same report from a signal handler, on a stack of its own (a guest stack overflow lands here too) */
static void crash_signal(int sig, siginfo_t *si, void *uc) {
    (void)uc;
    printf("\nHOST SIGNAL %d (%s) at address 0x%llx\n", sig, strsignal(sig), (unsigned long long)(uintptr_t)si->si_addr);
#ifdef __APPLE__
    {   /* macOS: the instruction that faulted (backtrace() from a handler starts at its caller) */
        void *pc = (void *)(uintptr_t)((ucontext_t *)uc)->uc_mcontext->__ss.__pc;
        Dl_info di;
        if (dladdr(pc, &di) && di.dli_sname) printf("  at host %p %s+0x%lx\n", pc, di.dli_sname, (unsigned long)((uintptr_t)pc - (uintptr_t)di.dli_saddr));
        else printf("  at host %p\n", pc);
    }
#endif
    dump_guest_registers();
    printf("guest call stack (innermost first):\n");
    void *pcs[400];
    int n = backtrace(pcs, 400);
    uint64_t last = 0;
    for (int i = 0, shown = 0; i < n && shown < 40; i++) {
        uint64_t g = guest_function_of((uint64_t)(uintptr_t)pcs[i]);
        if (g && g != last) { printf("  f_%llx\n", (unsigned long long)g); shown++; last = g; }
#ifdef __APPLE__
        if (!g && i < 16) { Dl_info di; if (dladdr(pcs[i], &di) && di.dli_sname) printf("  host %p %s+0x%lx\n", pcs[i], di.dli_sname, (unsigned long)((uintptr_t)pcs[i] - (uintptr_t)di.dli_saddr)); else printf("  host %p\n", pcs[i]); }
#else
        if (!g && i < 16) printf("  host %p\n", pcs[i]);   /* addr2line -e cereza-game / libgame.so */
#endif
    }
    report_and_exit(4);
}
#ifdef __linux__
/* Test aid (Linux): `kill -USR1 <pid>` prints the guest call stack of every thread (a hang without ptrace rights).
 * The handler of SIGUSR1 sends SIGUSR2 to each thread in turn; each writes its own stack with write(2). */
#include <dirent.h>
#include <sys/syscall.h>
static volatile int g_stack_done;
static void stack_signal(int sig) {
    (void)sig;
    long tid = (long)syscall(SYS_gettid);
    const char *nm = guest_thread_name_of((DWORD)tid);
    Ctx *c = t_cur_ctx;
    char b[2048]; int n = snprintf(b, sizeof b, "thread %ld %s:", tid, nm ? nm : "-");
    if (c) {      /* the host unwinder stops before the lifted code: the guest's own frame chain (x29), within its stack */
        uint64_t sp = c->x[31], fp = c->x[29];
        n += snprintf(b + n, sizeof b - (size_t)n, " in f_%llx lr %llx |", (unsigned long long)c->fn, (unsigned long long)c->x[30]);
        for (int i = 0; i < 24 && fp >= sp && fp - sp < (8u << 20) && !(fp & 7) && n < (int)sizeof b - 24; i++) {
            const uint64_t *f = (const uint64_t *)(uintptr_t)fp;
            n += snprintf(b + n, sizeof b - (size_t)n, " %llx", (unsigned long long)f[1]);
            if (f[0] <= fp) break;
            fp = f[0];
        }
    }
    b[n++] = '\n';
    if (write(1, b, (size_t)n) < 0) {}
    g_stack_done = 1;
}
static void stacks_signal(int sig) {
    (void)sig;
    DIR *d = opendir("/proc/self/task");
    struct dirent *e;
    long self = (long)syscall(SYS_gettid);
    if (write(1, "guest stacks of all threads (innermost first):\n", 47) < 0) {}
    while (d && (e = readdir(d))) {
        long tid = atol(e->d_name);
        if (tid <= 0) continue;
        if (tid == self) { stack_signal(SIGUSR2); continue; }
        g_stack_done = 0;
        syscall(SYS_tgkill, (long)getpid(), tid, SIGUSR2);
        for (int w = 0; w < 200 && !g_stack_done; w++) usleep(1000);
    }
    if (d) closedir(d);
}
#endif
static void install_crash_handler(void) {
#ifdef __linux__
    signal(SIGUSR1, stacks_signal);
    signal(SIGUSR2, stack_signal);
#endif
    static uint8_t alt[1 << 16];
    stack_t ss = { .ss_sp = alt, .ss_size = sizeof alt };
    sigaltstack(&ss, NULL);
    struct sigaction sa = { .sa_sigaction = crash_signal, .sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND };
    sigemptyset(&sa.sa_mask);
    for (int sig = 0, sigs[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT }; sig < 5; sig++) sigaction(sigs[sig], &sa, NULL);
}

void hostrt_crash_install(void) {
    install_crash_handler();
}
#endif
