/* nn::os threading and synchronisation: contract between the modules (included only by them).
 *   os_threads.c         orchestrator: register_thread_imports, ConvertToTimeSpan, GenerateRandomBytes
 *   os_threads_sync.c    the guest-object table, mutexes, events, condition variables, semaphores, MultiWait
 *   os_threads_thread.c  threads, their names / priorities / core masks, TLS slots, fibers, the thread report
 *   os_threads_sched.c   SleepThread / YieldThread, priorities and the opt-in console core model
 *
 * Guest synchronisation objects (MutexType, EventType, ...) are opaque here: each one is identified by its guest
 * address and backed by a host object kept in a side table, so the guest layout never has to be known. */
#ifndef OS_THREADS_INTERNAL_H
#define OS_THREADS_INTERNAL_H

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <malloc.h>
#include <windows.h>
#include "runtime.h"
#include "hostrt.h"

/* L1 round 3, TEST ONLY: guest sync calls during the WT_L1_TRACE window (display.c) */
int display_l1_trace(void); double display_l1_ms(void); const char *guest_thread_name_of(DWORD tid);
#define L1O(what, key) do { if (display_l1_trace()) { const char *n_ = guest_thread_name_of(GetCurrentThreadId()); printf("l1-trace: %+8.2f %-26s lr %09llx %s %llx%c", display_l1_ms(), n_ ? n_ : "?", (unsigned long long)c->x[30], what, (unsigned long long)(key), 10); } } while (0)

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define A4 (c->x[4])
#define RET(v) (c->x[0] = (uint64_t)(v))

typedef struct Obj {
    uint64_t key;
    struct Obj *next;
    CRITICAL_SECTION cs;
    CONDITION_VARIABLE cv;
    int signaled, autoclear;
    int count, max;
    uint64_t *buf, cap, len, head;
    HANDLE thread;
    uint64_t fn, arg, stack, stack_size, name;
    int priority, finished;
    void *fiber;
    uint64_t tp;                             /* fibers: thread block (tpidr) of the host thread that runs the fiber now */
    int ideal_core, core_set;                /* threads: nn::os ideal core and affinity mask as the game set them */
    uint64_t core_mask;
    uint64_t target, user;
    struct Obj *holders[64];
    int holder_count;
} Obj;

/* os_threads_sync.c: the host object of guest address `key`, made on first use */
Obj *os_obj(uint64_t key);
void os_register_sync_imports(void);

/* os_threads_sched.c */
DWORD os_ns_to_ms(int64_t ns);
int os_console_cores(void);                          /* WT_OS_CONSOLE_CORES on and possible */
int os_console_core_now(void);                       /* console core 0..2 the thread is on now, -1 = not known */
void os_apply_sched(HANDLE h, uint64_t core_mask);
int os_host_priority(int prio);
void os_register_sched_imports(void);

/* os_threads_thread.c */
void os_register_thread_obj_imports(void);
void os_register_fiber_imports(void);

#endif
