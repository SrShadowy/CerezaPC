#ifndef _WIN32
#include "plat_posix_internal.h"
#ifndef __APPLE__
#include <ucontext.h>
#endif

static void *thread_entry(void *p) {
    PH *h = p;
    h->tid = (pid_t)plat_self_tid();
#ifdef __APPLE__
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);   /* the performance cores: every runtime thread serves the frame */
#endif
    pthread_mutex_lock(&h->m);
    while (h->suspended) pthread_cond_wait(&h->cv, &h->m);
    pthread_mutex_unlock(&h->m);
    DWORD code = h->fn(h->arg);
    pthread_mutex_lock(&h->m);
    h->code = code;
    h->signaled = 1;
    pthread_cond_broadcast(&h->cv);
    pthread_mutex_unlock(&h->m);
    plat_ph_release(h);
    return NULL;
}

HANDLE CreateThread(SECURITY_ATTRIBUTES *sa, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD flags, DWORD *id) {
    (void)sa;
    PH *h = plat_ph_new(H_THREAD, 2);       /* one reference for the handle, one for the running thread */
    if (!h) return NULL;
    h->fn = fn;
    h->arg = arg;
    h->suspended = (flags & CREATE_SUSPENDED) != 0;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    stack = stack ? (stack + 0xffff) & ~(SIZE_T)0xffff : (SIZE_T)8 << 20;   /* whole pages of any host (macOS refuses others); Windows' default is 1 MB; the guest runs on its own stacks */
    pthread_attr_setstacksize(&at, stack);
    pthread_t th;
    int e = pthread_create(&th, &at, thread_entry, h);
    pthread_attr_destroy(&at);
    if (e) { free(h); errno = e; return NULL; }
    if (id) {
        while (!h->tid) sched_yield();
        *id = (DWORD)h->tid;
    }
    return h;
}

HANDLE GetCurrentThread(void) { return PSEUDO_THREAD; }
DWORD GetCurrentThreadId(void) { return plat_self_tid(); }

DWORD GetThreadId(HANDLE h) {
    if (h == PSEUDO_THREAD) return GetCurrentThreadId();
    PH *p = h;
    if (!p || p->kind != H_THREAD) return 0;
    while (!p->tid && !p->suspended) sched_yield();   /* just created: its id is a moment away */
    return (DWORD)p->tid;
}

DWORD ResumeThread(HANDLE h) {
    PH *p = h;
    if (!p || h == PSEUDO_THREAD || p->kind != H_THREAD) return (DWORD)-1;
    pthread_mutex_lock(&p->m);
    DWORD was = (DWORD)p->suspended;
    p->suspended = 0;
    pthread_cond_broadcast(&p->cv);
    pthread_mutex_unlock(&p->m);
    return was;
}

/* shortcut: a running thread cannot be suspended (the samplers and watchdogs that do it skip the thread); port with signals if they matter */
DWORD SuspendThread(HANDLE h) { (void)h; errno = ENOTSUP; return (DWORD)-1; }
/* shortcut: priorities are not applied (needs CAP_SYS_NICE or rtkit for anything above normal) */
BOOL SetThreadPriority(HANDLE h, int prio) { (void)h; (void)prio; return TRUE; }
int GetThreadPriority(HANDLE h) { (void)h; return THREAD_PRIORITY_NORMAL; }

BOOL GetExitCodeThread(HANDLE h, DWORD *code) {
    PH *p = h;
    pthread_mutex_lock(&p->m);
    *code = p->signaled ? p->code : 259 /* STILL_ACTIVE */;
    pthread_mutex_unlock(&p->m);
    return TRUE;
}

HANDLE CreateEventA(SECURITY_ATTRIBUTES *sa, BOOL manual, BOOL initial, LPCSTR name) {
    (void)sa; (void)name;
    PH *h = plat_ph_new(H_EVENT, 1);
    if (h) { h->manual = manual; h->signaled = initial; }
    return h;
}

BOOL SetEvent(HANDLE h) {
    PH *p = h;
    pthread_mutex_lock(&p->m);
    p->signaled = 1;
    pthread_cond_broadcast(&p->cv);
    pthread_mutex_unlock(&p->m);
    return TRUE;
}

BOOL ResetEvent(HANDLE h) {
    PH *p = h;
    pthread_mutex_lock(&p->m);
    p->signaled = 0;
    pthread_mutex_unlock(&p->m);
    return TRUE;
}

HANDLE CreateSemaphoreA(SECURITY_ATTRIBUTES *sa, LONG initial, LONG max, LPCSTR name) {
    (void)sa; (void)name;
    PH *h = plat_ph_new(H_SEM, 1);
    if (h) { h->count = initial; h->max = max; }
    return h;
}

BOOL ReleaseSemaphore(HANDLE h, LONG n, LONG *prev) {
    PH *p = h;
    pthread_mutex_lock(&p->m);
    if (prev) *prev = p->count;
    int ok = n > 0 && p->count <= p->max - n;
    if (ok) {
        p->count += n;
        pthread_cond_broadcast(&p->cv);
    }
    pthread_mutex_unlock(&p->m);
    return ok;
}

HANDLE CreateMutexA(SECURITY_ATTRIBUTES *sa, BOOL owned, LPCSTR name) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static struct { char name[128]; PH *h; } named[16];
    PH *h = NULL;
    pthread_mutex_lock(&lock);
    for (int i = 0; name && i < 16 && !h; i++) {
        if (named[i].h && !strcmp(named[i].name, name)) {
            h = named[i].h;
            __atomic_add_fetch(&h->refs, 1, __ATOMIC_ACQ_REL);
        }
    }
    if (!h) {
        h = (PH *)CreateSemaphoreA(sa, 1, 1, NULL);   /* a mutex nobody takes twice from one thread: a semaphore of 1 */
        for (int i = 0; name && h && i < 16; i++) {
            if (!named[i].h) {
                snprintf(named[i].name, sizeof named[i].name, "%s", name);
                named[i].h = h;
                h->refs++;
                break;
            }
        }
    }
    pthread_mutex_unlock(&lock);
    if (h && owned) WaitForSingleObject(h, INFINITE);
    return h;
}

BOOL ReleaseMutex(HANDLE h) { return ReleaseSemaphore(h, 1, NULL); }

void GetSystemTimeAsFileTime(FILETIME *ft) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    uint64_t t = (uint64_t)ts.tv_sec * 10000000 + (uint64_t)ts.tv_nsec / 100 + 116444736000000000ull;   /* 1601 -> 1970 */
    ft->dwLowDateTime = (DWORD)t;
    ft->dwHighDateTime = (DWORD)(t >> 32);
}

static void to_systemtime(const struct tm *t, long ns, SYSTEMTIME *st) {
    st->wYear = (WORD)(t->tm_year + 1900);
    st->wMonth = (WORD)(t->tm_mon + 1);
    st->wDayOfWeek = (WORD)t->tm_wday;
    st->wDay = (WORD)t->tm_mday;
    st->wHour = (WORD)t->tm_hour;
    st->wMinute = (WORD)t->tm_min;
    st->wSecond = (WORD)t->tm_sec;
    st->wMilliseconds = (WORD)(ns / 1000000);
}

void GetLocalTime(SYSTEMTIME *st) {
    struct timespec ts;
    struct tm t;
    clock_gettime(CLOCK_REALTIME, &ts);
    localtime_r(&ts.tv_sec, &t);
    to_systemtime(&t, ts.tv_nsec, st);
}

void GetSystemTime(SYSTEMTIME *st) {
    struct timespec ts;
    struct tm t;
    clock_gettime(CLOCK_REALTIME, &ts);
    gmtime_r(&ts.tv_sec, &t);
    to_systemtime(&t, ts.tv_nsec, st);
}

HANDLE CreateWaitableTimerExW(SECURITY_ATTRIBUTES *sa, LPCWSTR name, DWORD flags, DWORD access) {
    (void)sa; (void)name; (void)access;
    PH *h = plat_ph_new(H_TIMER, 1);
    if (h) h->manual = (flags & 1) != 0;       /* CREATE_WAITABLE_TIMER_MANUAL_RESET */
    return h;
}

BOOL SetWaitableTimer(HANDLE h, const LARGE_INTEGER *due, LONG period, void *fn, LPVOID arg, BOOL resume) {
    (void)fn; (void)arg; (void)resume;
    PH *p = h;
    if (period) return FALSE;                   /* not used by the runtime */
    int64_t ns;
    if (due->QuadPart <= 0) {
        ns = plat_mono_ns() - due->QuadPart * 100;   /* negative: relative, in 100 ns */
    } else {                                         /* positive: absolute FILETIME (100 ns since 1601) */
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        int64_t now = (int64_t)(((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime);
        ns = plat_mono_ns() + (due->QuadPart - now) * 100;
    }
    pthread_mutex_lock(&p->m);
    p->due = ns;
    p->signaled = 0;
    pthread_cond_broadcast(&p->cv);
    pthread_mutex_unlock(&p->m);
    return TRUE;
}

static int ph_ready(PH *p) {
    if (p->kind == H_SEM) return p->count > 0;
    if (p->kind == H_TIMER && p->due && plat_mono_ns() >= p->due) {
        p->signaled = 1;
        p->due = 0;
    }
    return p->signaled;
}

static void ph_consume(PH *p) {
    if (p->kind == H_SEM) p->count--;
    else if ((p->kind == H_EVENT || p->kind == H_TIMER) && !p->manual) p->signaled = 0;
}

DWORD WaitForSingleObject(HANDLE h, DWORD ms) {
    if (!h || h == INVALID_HANDLE_VALUE || h == PSEUDO_THREAD) return WAIT_FAILED;
    PH *p = h;
    int64_t deadline = ms == INFINITE ? INT64_MAX : plat_mono_ns() + (int64_t)ms * 1000000;
    pthread_mutex_lock(&p->m);
    while (!ph_ready(p)) {
        int64_t until = deadline;
        if (p->kind == H_TIMER && p->due && p->due < until) until = p->due;
        if (until == INT64_MAX) {
            pthread_cond_wait(&p->cv, &p->m);
        } else {
            if (plat_mono_ns() >= deadline) {
                pthread_mutex_unlock(&p->m);
                return WAIT_TIMEOUT;
            }
            plat_ph_wait_until(p, until);
        }
    }
    ph_consume(p);
    pthread_mutex_unlock(&p->m);
    return WAIT_OBJECT_0;
}

DWORD WaitForMultipleObjects(DWORD n, const HANDLE *h, BOOL all, DWORD ms) {
    int64_t deadline = ms == INFINITE ? INT64_MAX : plat_mono_ns() + (int64_t)ms * 1000000;
    if (all) {   /* shortcut: waits one after the other, so objects are not taken atomically (the runtime waits for threads only) */
        for (DWORD i = 0; i < n; i++) {
            int64_t left = deadline == INT64_MAX ? -1 : (deadline - plat_mono_ns()) / 1000000;
            DWORD w = left < 0 ? (deadline == INT64_MAX ? INFINITE : 0) : (DWORD)left;
            if (WaitForSingleObject(h[i], w) != WAIT_OBJECT_0) return WAIT_TIMEOUT;
        }
        return WAIT_OBJECT_0;
    }
    for (;;) {   /* shortcut: any-of polls every millisecond */
        for (DWORD i = 0; i < n; i++) if (WaitForSingleObject(h[i], 0) == WAIT_OBJECT_0) return WAIT_OBJECT_0 + i;
        if (plat_mono_ns() >= deadline) return WAIT_TIMEOUT;
        Sleep(1);
    }
}

void InitializeCriticalSection(CRITICAL_SECTION *cs) {
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(cs, &a);
    pthread_mutexattr_destroy(&a);
}

static BOOL cv_wait(CONDITION_VARIABLE *cv, pthread_mutex_t *m, DWORD ms) {
    if (ms == INFINITE) return pthread_cond_wait(cv, m) == 0;
    struct timespec ts = plat_realtime_after(ms);   /* CONDITION_VARIABLE_INIT gives the default clock: CLOCK_REALTIME */
    if (pthread_cond_timedwait(cv, m, &ts) == ETIMEDOUT) { errno = ETIMEDOUT; return FALSE; }
    return TRUE;
}

BOOL SleepConditionVariableCS(CONDITION_VARIABLE *cv, CRITICAL_SECTION *cs, DWORD ms) { return cv_wait(cv, cs, ms); }
BOOL SleepConditionVariableSRW(CONDITION_VARIABLE *cv, SRWLOCK *l, DWORD ms, ULONG flags) { (void)flags; return cv_wait(cv, l, ms); }

static pthread_mutex_t g_once_lock = PTHREAD_MUTEX_INITIALIZER;
BOOL InitOnceExecuteOnce(INIT_ONCE *once, BOOL (*fn)(INIT_ONCE *, PVOID, PVOID *), PVOID param, PVOID *ctx) {
    if (__atomic_load_n(&once->done, __ATOMIC_ACQUIRE)) return TRUE;
    pthread_mutex_lock(&g_once_lock);   /* one lock for every once: they run rarely and briefly */
    BOOL ok = TRUE;
    if (!once->done) {
        ok = fn(once, param, ctx);
        if (ok) __atomic_store_n(&once->done, 1, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&g_once_lock);
    return ok;
}

DWORD FlsAlloc(void (*dtor)(PVOID)) {
    pthread_key_t k;
    return pthread_key_create(&k, dtor) ? FLS_OUT_OF_INDEXES : (DWORD)k;
}

#ifdef __APPLE__
typedef struct { uint64_t x[12], sp, d[8]; } FiberCtx;      /* x19..x28, x29, x30 */
void wt_fiber_swap(FiberCtx *from, const FiberCtx *to);
void wt_fiber_start(void);
__asm__(".text\n.p2align 2\n.globl _wt_fiber_swap\n_wt_fiber_swap:\n"
        "  stp x19, x20, [x0, #0]\n  stp x21, x22, [x0, #16]\n  stp x23, x24, [x0, #32]\n  stp x25, x26, [x0, #48]\n"
        "  stp x27, x28, [x0, #64]\n  stp x29, x30, [x0, #80]\n  mov x9, sp\n  str x9, [x0, #96]\n"
        "  stp d8, d9, [x0, #104]\n  stp d10, d11, [x0, #120]\n  stp d12, d13, [x0, #136]\n  stp d14, d15, [x0, #152]\n"
        "  ldp x19, x20, [x1, #0]\n  ldp x21, x22, [x1, #16]\n  ldp x23, x24, [x1, #32]\n  ldp x25, x26, [x1, #48]\n"
        "  ldp x27, x28, [x1, #64]\n  ldp x29, x30, [x1, #80]\n  ldr x9, [x1, #96]\n  mov sp, x9\n"
        "  ldp d8, d9, [x1, #104]\n  ldp d10, d11, [x1, #120]\n  ldp d12, d13, [x1, #136]\n  ldp d14, d15, [x1, #152]\n"
        "  ret\n"
        ".globl _wt_fiber_start\n_wt_fiber_start:\n  mov x0, x19\n  bl _wt_fiber_run\n  brk #1\n");
typedef struct Fiber { FiberCtx uc; LPFIBER_START_ROUTINE fn; void *arg, *stack; size_t stack_size; } Fiber;
static __thread Fiber *t_fiber;
void wt_fiber_run(Fiber *f) { f->fn(f->arg); _exit(70); }
#else
typedef struct Fiber { ucontext_t uc; LPFIBER_START_ROUTINE fn; void *arg, *stack; size_t stack_size; } Fiber;
static __thread Fiber *t_fiber;
static void fiber_entry(void) { t_fiber->fn(t_fiber->arg); _exit(70); }
#endif

LPVOID ConvertThreadToFiber(LPVOID arg) {
    Fiber *f = calloc(1, sizeof *f);
    if (f) { f->arg = arg; t_fiber = f; }
    return f;
}

LPVOID CreateFiberEx(SIZE_T commit, SIZE_T reserve, DWORD flags, LPFIBER_START_ROUTINE fn, LPVOID arg) {
    (void)commit; (void)flags;
    Fiber *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->stack_size = reserve ? reserve : (SIZE_T)1 << 20;
    f->stack = mmap(NULL, f->stack_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0);
    if (f->stack == MAP_FAILED) { free(f); return NULL; }
    f->fn = fn;
    f->arg = arg;
#ifdef __APPLE__
    f->uc.x[0] = (uint64_t)(uintptr_t)f;
    f->uc.x[11] = (uint64_t)(uintptr_t)wt_fiber_start;
    f->uc.sp = ((uint64_t)(uintptr_t)f->stack + f->stack_size) & ~(uint64_t)15;
#else
    getcontext(&f->uc);
    f->uc.uc_stack.ss_sp = f->stack;
    f->uc.uc_stack.ss_size = f->stack_size;
    f->uc.uc_link = NULL;
    makecontext(&f->uc, fiber_entry, 0);
#endif
    return f;
}

void SwitchToFiber(LPVOID fiber) {
    Fiber *from = t_fiber, *to = fiber;
    t_fiber = to;
#ifdef __APPLE__
    wt_fiber_swap(&from->uc, &to->uc);
#else
    swapcontext(&from->uc, &to->uc);
#endif
}

void DeleteFiber(LPVOID fiber) {
    Fiber *f = fiber;
    if (f->stack) munmap(f->stack, f->stack_size);
    free(f);
}
#endif
