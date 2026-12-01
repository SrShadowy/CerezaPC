/* CerezaPC Platform Abstraction Layer - Synchronization and Timing
 * Pure POSIX implementation for Linux First runtime.
 * Budget: <= 150 lines. Strict cleanroom: zero <windows.h> leakage. */
#ifndef CEREZAPC_OS_SYNC_H
#define CEREZAPC_OS_SYNC_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#ifndef _WIN32
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <sched.h>
#include <signal.h>
#include <sys/types.h>
#endif

#define OS_TICK_HZ 19200000ULL

#ifdef _WIN32
/* Fase 8.4: mesmo contrato, implementacao isolada em os_sync_win.c. */
#include "os_sync_win.h"
#else
typedef pthread_mutex_t os_mutex_t;
typedef pthread_cond_t  os_cond_t;

#define OS_MUTEX_INITIALIZER PTHREAD_MUTEX_INITIALIZER
#define OS_COND_INITIALIZER  PTHREAD_COND_INITIALIZER

static inline void os_mutex_init(os_mutex_t *m) { pthread_mutex_init(m, NULL); }
static inline void os_mutex_lock(os_mutex_t *m) { pthread_mutex_lock(m); }
static inline int  os_mutex_trylock(os_mutex_t *m) { return pthread_mutex_trylock(m) == 0 ? 1 : 0; }
static inline void os_mutex_unlock(os_mutex_t *m) { pthread_mutex_unlock(m); }
static inline void os_mutex_destroy(os_mutex_t *m) { pthread_mutex_destroy(m); }

static inline void os_cond_init(os_cond_t *cv) { pthread_cond_init(cv, NULL); }
static inline void os_cond_wait(os_cond_t *cv, os_mutex_t *m) { pthread_cond_wait(cv, m); }
static inline int  os_cond_timedwait_ms(os_cond_t *cv, os_mutex_t *m, uint32_t ms) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += ms / 1000;
    ts.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }
    return pthread_cond_timedwait(cv, m, &ts) == 0 ? 0 : -1;
}
static inline void os_cond_signal(os_cond_t *cv) { pthread_cond_signal(cv); }
static inline void os_cond_broadcast(os_cond_t *cv) { pthread_cond_broadcast(cv); }
static inline void os_cond_destroy(os_cond_t *cv) { pthread_cond_destroy(cv); }

static inline uint64_t os_get_system_tick(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * OS_TICK_HZ + ((uint64_t)ts.tv_nsec * OS_TICK_HZ) / 1000000000ULL;
}

static inline uint64_t os_get_system_tick_freq(void) {
    return OS_TICK_HZ;
}

static inline void os_sleep_ms(uint32_t ms) {
    struct timespec req = {
        .tv_sec = (time_t)(ms / 1000),
        .tv_nsec = (long)(ms % 1000) * 1000000L
    };
    nanosleep(&req, NULL);
}

static inline void os_yield(void) {
    sched_yield();
}

/* Fase 8.5: trava recursiva e leitura/escrita (corpo POSIX em arquivo proprio). */
#include "os_lock_posix.h"

static inline uint32_t os_get_pid(void) {
    return (uint32_t)getpid();
}

static inline int os_is_process_alive(uint32_t pid) {
    if (pid == 0) return 0;
    return kill((pid_t)pid, 0) == 0 ? 1 : 0;
}

static inline int32_t os_atomic_cmpxchg32(volatile int32_t *ptr, int32_t oldv, int32_t newv) {
    int32_t expected = oldv;
    __atomic_compare_exchange_n(ptr, &expected, newv, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expected;
}

static inline int64_t os_atomic_cmpxchg64(volatile int64_t *ptr, int64_t oldv, int64_t newv) {
    int64_t expected = oldv;
    __atomic_compare_exchange_n(ptr, &expected, newv, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expected;
}

static inline int32_t os_atomic_add32(volatile int32_t *ptr, int32_t val) {
    return __atomic_fetch_add(ptr, val, __ATOMIC_SEQ_CST);
}

static inline int64_t os_atomic_add64(volatile int64_t *ptr, int64_t val) {
    return __atomic_fetch_add(ptr, val, __ATOMIC_SEQ_CST);
}

#endif /* _WIN32 */

#endif /* CEREZAPC_OS_SYNC_H */
