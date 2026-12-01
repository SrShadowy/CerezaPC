/* nn::os synchronisation: the guest-object table (every MutexType, EventType, ... keyed by its guest address), mutexes
 * (and the libc++ / pthread mutex imports), events, condition variables, semaphores and MultiWait. The table look-up
 * stays in this file because every lock / unlock / event call goes through it. Contract: os_threads_internal.h. */
#include "os_threads_internal.h"

#define BUCKETS 65536
static Obj *g_table[BUCKETS];
static SRWLOCK g_table_lock = SRWLOCK_INIT;

/* Round 17 (P3 section 16): every lock / unlock / event call of every guest thread came through this look-up, which
 * took ONE process-wide lock exclusively. Records are never removed and a record's key and next pointer never change
 * once it is in the table, so a look-up can walk the bucket without the lock; only a miss takes the lock (and looks
 * again under it). WT_OBJ_LOCKFREE=0: the lock at every look-up, as before. */
#define OBJ_LOCKFREE_DEFAULT 0
static int g_obj_lf = -1;
static Obj *obj(uint64_t key) {
    unsigned h = (unsigned)((key >> 3) * 2654435761u) & (BUCKETS - 1);
    if (g_obj_lf < 0) { const char *e = getenv("WT_OBJ_LOCKFREE"); g_obj_lf = e && e[0] ? atoi(e) != 0 : OBJ_LOCKFREE_DEFAULT; }
    if (g_obj_lf) {
        Obj *f = *(Obj *volatile *)&g_table[h];
        while (f && f->key != key) f = f->next;
        if (f) return f;
    }
    AcquireSRWLockExclusive(&g_table_lock);
    Obj *o = g_table[h];
    while (o && o->key != key) o = o->next;
    if (!o) {
        o = calloc(1, sizeof *o);
        o->key = key;
        InitializeCriticalSection(&o->cs);
        InitializeConditionVariable(&o->cv);
        o->next = g_table[h];
        InterlockedExchangePointer((void *volatile *)&g_table[h], o);
    }
    ReleaseSRWLockExclusive(&g_table_lock);
    return o;
}
/* Forget an object so a new one created at the same address starts clean. */
static void obj_reset(uint64_t key) {
    Obj *o = obj(key);
    EnterCriticalSection(&o->cs);
    o->signaled = o->autoclear = o->count = o->max = 0;
    o->len = o->head = 0;
    o->holder_count = 0;
    LeaveCriticalSection(&o->cs);
}
Obj *os_obj(uint64_t key) { return obj(key); }      /* the other os_threads modules */

static void nothing(Ctx *c) { (void)c; }
static void ret0(Ctx *c) { RET(0); }

static void mtx_init(Ctx *c) { (void)obj(A0); }
/* Round 17, MEASUREMENT (WT_MUTEXSTAT=1; nothing runs without it): calls of the libc++ / nn::os mutex lock import, the
 * time in the table look-up and in the lock itself, and how many calls found the mutex taken, for the thread that
 * queues the presents (the game's main thread) and for all other threads; a line every 200,000 calls of the main thread. */
unsigned long nvn_front_present_tid(void);
static int g_mstat = -1;
static volatile LONG64 g_ms_calls[2], g_ms_look[2], g_ms_enter[2], g_ms_cont[2], g_ms_cont_tk[2];
static void mtx_lock_stat(Ctx *c) {
    LARGE_INTEGER t0, t1, t2;
    int k = GetCurrentThreadId() == nvn_front_present_tid() ? 0 : 1, cont;
    QueryPerformanceCounter(&t0);
    Obj *o = obj(A0);
    QueryPerformanceCounter(&t1);
    cont = !TryEnterCriticalSection(&o->cs);
    if (cont) EnterCriticalSection(&o->cs);
    QueryPerformanceCounter(&t2);
    InterlockedAdd64(&g_ms_look[k], t1.QuadPart - t0.QuadPart); InterlockedAdd64(&g_ms_enter[k], t2.QuadPart - t1.QuadPart);
    if (cont) { InterlockedIncrement64(&g_ms_cont[k]); InterlockedAdd64(&g_ms_cont_tk[k], t2.QuadPart - t1.QuadPart); }
    LONG64 n = InterlockedIncrement64(&g_ms_calls[k]);
    if (k == 0 && n % 200000 == 0) {
        static LONG64 last_t, last[2][5];
        LARGE_INTEGER fq; QueryPerformanceFrequency(&fq);
        double ns = 1e9 / (double)fq.QuadPart, secs = last_t ? (double)(t2.QuadPart - last_t) / (double)fq.QuadPart : 0;
        for (int i = 0; i < 2; i++) {
            LONG64 v[5] = {g_ms_calls[i], g_ms_look[i], g_ms_enter[i], g_ms_cont[i], g_ms_cont_tk[i]}, d[5];
            for (int q = 0; q < 5; q++) { d[q] = v[q] - last[i][q]; last[i][q] = v[q]; }
            if (secs > 0 && d[0] > 0)
                printf("os_mutexstat: %s: %lld lock calls in %.1f s (%.0f per 1/60 s), table look-up %.0f ns per call, the lock itself %.0f ns per call (%.3f ms per 1/60 s both together), found taken %lld times (%.2f %%), waited %.3f ms per 1/60 s for those, %.1f us each | look-up %s\n",
                       i ? "other threads" : "main thread", (long long)d[0], secs, (double)d[0] / secs / 60.0, (double)d[1] * ns / (double)d[0], (double)d[2] * ns / (double)d[0], (double)(d[1] + d[2]) * ns / 1e6 / secs / 60.0,
                       (long long)d[3], 100.0 * (double)d[3] / (double)d[0], (double)d[4] * ns / 1e6 / secs / 60.0, d[3] ? (double)d[4] * ns / 1e3 / (double)d[3] : 0.0, g_obj_lf ? "without the table lock" : "under the table lock");
        }
        last_t = t2.QuadPart;
        fflush(stdout);
    }
}
static void mtx_lock(Ctx *c) {
    if (g_mstat < 0) g_mstat = getenv("WT_MUTEXSTAT") != NULL;
    if (g_mstat) { mtx_lock_stat(c); return; }
    EnterCriticalSection(&obj(A0)->cs);
}
static void mtx_unlock(Ctx *c) { LeaveCriticalSection(&obj(A0)->cs); }
static void mtx_trylock(Ctx *c) { RET(TryEnterCriticalSection(&obj(A0)->cs) ? 1 : 0); }
/* hitch.c (WT_HITCH): host thread id that owns the guest mutex `key` now, 0 = nobody. Diagnostics only. */
DWORD os_mutex_owner(uint64_t key) { return key ? (DWORD)(uintptr_t)obj(key)->cs.OwningThread : 0; }
static void pmtx_lock(Ctx *c) { EnterCriticalSection(&obj(A0)->cs); RET(0); }
static void pmtx_unlock(Ctx *c) { LeaveCriticalSection(&obj(A0)->cs); RET(0); }

/* nn::os::EventClearMode: 0 = ManualClear, 1 = AutoClear */
static void ev_init(Ctx *c) { obj_reset(A0); Obj *o = obj(A0); o->signaled = (int)(A1 & 1); o->autoclear = A2 == 1; }
static void ev_signal(Ctx *c) {
    L1O("event SIGNAL", A0);
    Obj *o = obj(A0);
    EnterCriticalSection(&o->cs);
    o->signaled = 1;
    WakeAllConditionVariable(&o->cv);
    LeaveCriticalSection(&o->cs);
}
/* Host-side access to guest events (used for the display's vsync event). */
void os_init_event(uint64_t key, int autoclear) { obj_reset(key); Obj *o = obj(key); o->signaled = 0; o->autoclear = autoclear; }
void os_signal_event(uint64_t key) {
    Obj *o = obj(key);
    EnterCriticalSection(&o->cs);
    o->signaled = 1;
    WakeAllConditionVariable(&o->cv);
    LeaveCriticalSection(&o->cs);
}
static void ev_clear(Ctx *c) { Obj *o = obj(A0); EnterCriticalSection(&o->cs); o->signaled = 0; LeaveCriticalSection(&o->cs); }
static int ev_wait_ms(Obj *o, DWORD ms) {
    int ok = 1;
    EnterCriticalSection(&o->cs);
    while (!o->signaled) {
        if (!SleepConditionVariableCS(&o->cv, &o->cs, ms)) { ok = o->signaled; break; }
    }
    if (ok && o->autoclear) o->signaled = 0;
    LeaveCriticalSection(&o->cs);
    return ok;
}
static void ev_wait(Ctx *c) {
    L1O("event wait >", A0);
    LARGE_INTEGER p0, p1, pf;
    int probe = getenv("WT_TIMING_PROBE") != NULL;
    if (probe) QueryPerformanceCounter(&p0);
    ev_wait_ms(obj(A0), INFINITE);
    if (probe) {
        extern long long display_probe_frame(void);
        long long fr = display_probe_frame();
        if (fr == 179 || fr == 180) {
            QueryPerformanceCounter(&p1); QueryPerformanceFrequency(&pf);
            double ms = (double)(p1.QuadPart - p0.QuadPart) * 1000.0 / (double)pf.QuadPart;
            if (ms >= 1.5) {
                printf("[PROBE-EV] fr=%lld thr=%s tid=%lu key=%llx lr=%09llx ms=%.2f\n",
                       fr, guest_thread_name_of(GetCurrentThreadId()) ?: "?",
                       (unsigned long)GetCurrentThreadId(), (unsigned long long)A0,
                       (unsigned long long)c->x[30], ms);
                fflush(stdout);
            }
        }
    }
    L1O("event wait <", A0);
}
static void ev_trywait(Ctx *c) { RET(ev_wait_ms(obj(A0), 0)); }
static void ev_timedwait(Ctx *c) {
    uint64_t k_ = A0; L1O("event timedwait >", k_);
    LARGE_INTEGER p0, p1, pf;
    int probe = getenv("WT_TIMING_PROBE") != NULL;
    if (probe) QueryPerformanceCounter(&p0);
    int r = ev_wait_ms(obj(A0), os_ns_to_ms((int64_t)A1));
    if (probe) {
        extern long long display_probe_frame(void);
        long long fr = display_probe_frame();
        if (fr >= 174 && fr <= 180) {
            QueryPerformanceCounter(&p1); QueryPerformanceFrequency(&pf);
            double ms = (double)(p1.QuadPart - p0.QuadPart) * 1000.0 / (double)pf.QuadPart;
            if (ms >= 1.5) { printf("[PROBE-EVT] fr=%lld thr=%s lr=%09llx ms=%.2f\n", fr, guest_thread_name_of(GetCurrentThreadId()) ?: "?", (unsigned long long)c->x[30], ms); fflush(stdout); }
        }
    }
    RET(r);
    L1O("event timedwait <", k_);
}

static void cv_wait(Ctx *c) {
    uint64_t k_ = A0; L1O("cv wait >", k_);
    LARGE_INTEGER p0, p1, pf;
    int probe = getenv("WT_TIMING_PROBE") != NULL;
    if (probe) QueryPerformanceCounter(&p0);
    SleepConditionVariableCS(&obj(A0)->cv, &obj(A1)->cs, INFINITE);
    if (probe) {
        extern long long display_probe_frame(void);
        long long fr = display_probe_frame();
        if (fr >= 170 && fr <= 185) {
            QueryPerformanceCounter(&p1); QueryPerformanceFrequency(&pf);
            double ms = (double)(p1.QuadPart - p0.QuadPart) * 1000.0 / (double)pf.QuadPart;
            if (ms >= 2.0) { printf("[PROBE-CV] fr=%lld thr=%s lr=%09llx ms=%.2f\n", fr, guest_thread_name_of(GetCurrentThreadId()) ?: "?", (unsigned long long)c->x[30], ms); fflush(stdout); }
        }
    }
    L1O("cv wait <", k_);
}
static void cv_signal(Ctx *c) { L1O("cv SIGNAL", A0); WakeConditionVariable(&obj(A0)->cv); }
static void cv_broadcast(Ctx *c) { L1O("cv BROADCAST", A0); WakeAllConditionVariable(&obj(A0)->cv); }
/* program 1 (the picture book): nn::os::ConditionVariableStatus, 0 timed out, 1 woken */
static void cv_timedwait(Ctx *c) {
    LARGE_INTEGER p0, p1, pf;
    int probe = getenv("WT_TIMING_PROBE") != NULL;
    if (probe) QueryPerformanceCounter(&p0);
    int r = SleepConditionVariableCS(&obj(A0)->cv, &obj(A1)->cs, os_ns_to_ms((int64_t)A2)) ? 1 : 0;
    if (probe) {
        extern long long display_probe_frame(void);
        long long fr = display_probe_frame();
        if (fr >= 174 && fr <= 180) {
            QueryPerformanceCounter(&p1); QueryPerformanceFrequency(&pf);
            double ms = (double)(p1.QuadPart - p0.QuadPart) * 1000.0 / (double)pf.QuadPart;
            if (ms >= 1.5) { printf("[PROBE-CVT] fr=%lld thr=%s lr=%09llx ms=%.2f\n", fr, guest_thread_name_of(GetCurrentThreadId()) ?: "?", (unsigned long long)c->x[30], ms); fflush(stdout); }
        }
    }
    RET(r);
}

static void sem_init(Ctx *c) { obj_reset(A0); Obj *o = obj(A0); o->count = (int)A1; o->max = (int)A2; }
static void sem_acquire(Ctx *c) {
    L1O("semaphore acquire", A0);
    LARGE_INTEGER p0, p1, pf;
    int probe = getenv("WT_TIMING_PROBE") != NULL;
    if (probe) QueryPerformanceCounter(&p0);
    Obj *o = obj(A0);
    EnterCriticalSection(&o->cs);
    while (o->count <= 0) SleepConditionVariableCS(&o->cv, &o->cs, INFINITE);
    o->count--;
    LeaveCriticalSection(&o->cs);
    if (probe) {
        extern long long display_probe_frame(void);
        long long fr = display_probe_frame();
        if (fr >= 170 && fr <= 185) {
            QueryPerformanceCounter(&p1); QueryPerformanceFrequency(&pf);
            double ms = (double)(p1.QuadPart - p0.QuadPart) * 1000.0 / (double)pf.QuadPart;
            if (ms >= 2.0) { printf("[PROBE-SEM] fr=%lld thr=%s lr=%09llx ms=%.2f\n", fr, guest_thread_name_of(GetCurrentThreadId()) ?: "?", (unsigned long long)c->x[30], ms); fflush(stdout); }
        }
    }
}
static void sem_release(Ctx *c) {
    L1O("semaphore RELEASE", A0);
    Obj *o = obj(A0);
    EnterCriticalSection(&o->cs);
    if (o->count < o->max) o->count++;               /* nn::os semaphores saturate at their maximum */
    WakeConditionVariable(&o->cv);
    LeaveCriticalSection(&o->cs);
}
/* [Recomps#1] ReleaseSemaphore(SemaphoreType *, int count): our game's form (the R2 boot deadlocked on it: the job system
 * [game 0x7100dae148] releases n at once while the main thread waits in AcquireSemaphore [0x7100dae18c]). Same rule as
 * above, n times; every waiter is woken because several may now proceed. */
static void sem_release_n(Ctx *c) {
    L1O("semaphore RELEASE n", A0);
    Obj *o = obj(A0);
    int n = (int)A1;
    EnterCriticalSection(&o->cs);
    while (n-- > 0 && o->count < o->max) o->count++;
    WakeAllConditionVariable(&o->cv);
    LeaveCriticalSection(&o->cs);
}

static void mw_init(Ctx *c) { obj_reset(A0); }
static void mw_holder_init(Ctx *c) { Obj *h = obj(A0); h->target = A1; h->user = 0; }
static void mw_link(Ctx *c) { Obj *m = obj(A0); if (m->holder_count < 64) m->holders[m->holder_count++] = obj(A1); }
static void mw_unlink(Ctx *c) {
    Obj *h = obj(A0);
    AcquireSRWLockExclusive(&g_table_lock);
    for (int b = 0; b < BUCKETS; b++)
        for (Obj *m = g_table[b]; m; m = m->next)
            for (int i = 0; i < m->holder_count; i++)
                if (m->holders[i] == h) { m->holders[i] = m->holders[--m->holder_count]; i--; }
    ReleaseSRWLockExclusive(&g_table_lock);
}
static void mw_set_user(Ctx *c) { obj(A0)->user = A1; }
static void mw_get_user(Ctx *c) { RET(obj(A0)->user); }
static uint64_t mw_poll(Obj *m) {
    for (int i = 0; i < m->holder_count; i++) {
        Obj *t = obj(m->holders[i]->target);
        if (t->signaled || t->finished) return m->holders[i]->key;
    }
    return 0;
}
static void mw_waitany(Ctx *c) { Obj *m = obj(A0); uint64_t r; while (!(r = mw_poll(m))) Sleep(1); RET(r); }
static void mw_trywaitany(Ctx *c) { RET(mw_poll(obj(A0))); }

#define OS(n) "_ZN2nn2os" n
static const ImportDef sync_imports[] = {
    {OS("15InitializeMutexEPNS0_9MutexTypeEbi"), mtx_init}, {OS("13FinalizeMutexEPNS0_9MutexTypeE"), nothing},
    {OS("9LockMutexEPNS0_9MutexTypeE"), mtx_lock}, {OS("11UnlockMutexEPNS0_9MutexTypeE"), mtx_unlock}, {OS("12TryLockMutexEPNS0_9MutexTypeE"), mtx_trylock},
    {"pthread_mutex_init", ret0}, {"pthread_mutex_destroy", ret0}, {"pthread_mutex_lock", pmtx_lock}, {"pthread_mutex_unlock", pmtx_unlock},
    {"_ZNSt3__15mutex4lockEv", mtx_lock}, {"_ZNSt3__15mutex6unlockEv", mtx_unlock},
    {OS("15InitializeEventEPNS0_9EventTypeEbNS0_14EventClearModeE"), ev_init}, {OS("13FinalizeEventEPNS0_9EventTypeE"), nothing},
    {OS("11SignalEventEPNS0_9EventTypeE"), ev_signal}, {OS("10ClearEventEPNS0_9EventTypeE"), ev_clear}, {OS("9WaitEventEPNS0_9EventTypeE"), ev_wait},
    {OS("14TimedWaitEventEPNS0_9EventTypeENS_8TimeSpanE"), ev_timedwait},
    {OS("12TryWaitEventEPNS0_9EventTypeE"), ev_trywait},      /* a movie player polls its decoder events with it */
    {OS("20InitializeLightEventEPNS0_14LightEventTypeEbNS0_14EventClearModeE"), ev_init}, {OS("18FinalizeLightEventEPNS0_14LightEventTypeE"), nothing},
    {OS("16SignalLightEventEPNS0_14LightEventTypeE"), ev_signal}, {OS("15ClearLightEventEPNS0_14LightEventTypeE"), ev_clear},
    {OS("14WaitLightEventEPNS0_14LightEventTypeE"), ev_wait},
    {OS("18DestroySystemEventEPNS0_15SystemEventTypeE"), nothing},
    {OS("18TryWaitSystemEventEPNS0_15SystemEventTypeE"), ev_trywait}, {OS("15WaitSystemEventEPNS0_15SystemEventTypeE"), ev_wait},
    {OS("27InitializeConditionVariableEPNS0_21ConditionVariableTypeE"), mtx_init}, {OS("25FinalizeConditionVariableEPNS0_21ConditionVariableTypeE"), nothing},
    {OS("21WaitConditionVariableEPNS0_21ConditionVariableTypeEPNS0_9MutexTypeE"), cv_wait},
    {OS("26TimedWaitConditionVariableEPNS0_21ConditionVariableTypeEPNS0_9MutexTypeENS_8TimeSpanE"), cv_timedwait},
    {OS("23SignalConditionVariableEPNS0_21ConditionVariableTypeE"), cv_signal}, {OS("26BroadcastConditionVariableEPNS0_21ConditionVariableTypeE"), cv_broadcast},
    {"pthread_cond_broadcast", cv_broadcast}, {"pthread_cond_destroy", ret0},
    {OS("19InitializeSemaphoreEPNS0_13SemaphoreTypeEii"), sem_init}, {OS("17FinalizeSemaphoreEPNS0_13SemaphoreTypeE"), nothing},
    {OS("16AcquireSemaphoreEPNS0_13SemaphoreTypeE"), sem_acquire}, {OS("16ReleaseSemaphoreEPNS0_13SemaphoreTypeE"), sem_release},
    {OS("16ReleaseSemaphoreEPNS0_13SemaphoreTypeEi"), sem_release_n},          /* [Recomps#1] */
    {OS("19InitializeMultiWaitEPNS0_13MultiWaitTypeE"), mw_init}, {OS("17FinalizeMultiWaitEPNS0_13MultiWaitTypeE"), nothing},
    {OS("25InitializeMultiWaitHolderEPNS0_19MultiWaitHolderTypeEPNS0_9EventTypeE"), mw_holder_init},
    {OS("23FinalizeMultiWaitHolderEPNS0_19MultiWaitHolderTypeE"), nothing},
    {OS("19LinkMultiWaitHolderEPNS0_13MultiWaitTypeEPNS0_19MultiWaitHolderTypeE"), mw_link},
    {OS("21UnlinkMultiWaitHolderEPNS0_19MultiWaitHolderTypeE"), mw_unlink},
    {OS("26SetMultiWaitHolderUserDataEPNS0_19MultiWaitHolderTypeEm"), mw_set_user},
    {OS("26GetMultiWaitHolderUserDataEPKNS0_19MultiWaitHolderTypeE"), mw_get_user},
    {OS("7WaitAnyEPNS0_13MultiWaitTypeE"), mw_waitany}, {OS("10TryWaitAnyEPNS0_13MultiWaitTypeE"), mw_trywaitany},
};

void os_register_sync_imports(void) {
    register_imports(sync_imports, (int)(sizeof sync_imports / sizeof sync_imports[0]));
}
