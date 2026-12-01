/* CerezaPC Platform Abstraction Layer - Synchronization (contrato Windows/PE)
 * Mesmas funcoes de os_sync.h; implementacao em os_sync_win.c (Fase 8.4).
 * Tipo opaco alinhado: SRWLOCK / CONDITION_VARIABLE ficam só no .c, sem
 * vazar <windows.h> para os modulos HLE (AGENTS.md, Regra 5.5).
 * Budget: <= 150 linhas. */
#ifndef CEREZAPC_OS_SYNC_WIN_H
#define CEREZAPC_OS_SYNC_WIN_H

#include <stdint.h>

typedef struct { _Alignas(16) unsigned char bytes[64]; } os_mutex_t;
typedef struct { _Alignas(16) unsigned char bytes[64]; } os_cond_t;

#define OS_MUTEX_INITIALIZER {{0}}
#define OS_COND_INITIALIZER  {{0}}

void os_mutex_init(os_mutex_t *m);
void os_mutex_lock(os_mutex_t *m);
int os_mutex_trylock(os_mutex_t *m);
void os_mutex_unlock(os_mutex_t *m);
void os_mutex_destroy(os_mutex_t *m);

void os_cond_init(os_cond_t *cv);
void os_cond_wait(os_cond_t *cv, os_mutex_t *m);
int os_cond_timedwait_ms(os_cond_t *cv, os_mutex_t *m, uint32_t ms);
void os_cond_signal(os_cond_t *cv);
void os_cond_broadcast(os_cond_t *cv);
void os_cond_destroy(os_cond_t *cv);

/* Trava recursiva (Fase 8.5a). No PE e uma CRITICAL_SECTION, que ja e
 * recursiva e dona do thread; no Linux os_sync.h conta as reentradas sobre um
 * pthread_mutex_t. Mesmo contrato nos dois lados (nome e assinatura). */
typedef struct { _Alignas(16) unsigned char bytes[64]; } os_rmutex_t;

#define OS_RMUTEX_INITIALIZER {{0}}

uint64_t os_thread_id(void);
void os_rmutex_init(os_rmutex_t *m);
void os_rmutex_lock(os_rmutex_t *m);
void os_rmutex_unlock(os_rmutex_t *m);
void os_rmutex_destroy(os_rmutex_t *m);

/* Trava leitura/escrita (Fase 8.5): SRWLOCK no PE (compartilhado/exclusivo,
 * nao recursivo, sem upgrade rd->wr) e pthread_rwlock_t no Linux. */
typedef struct { _Alignas(16) unsigned char bytes[64]; } os_rwlock_t;

#define OS_RWLOCK_INITIALIZER {{0}}

void os_rwlock_init(os_rwlock_t *l);
void os_rwlock_rdlock(os_rwlock_t *l);
void os_rwlock_wrlock(os_rwlock_t *l);
void os_rwlock_unlock(os_rwlock_t *l);
void os_rwlock_destroy(os_rwlock_t *l);

uint64_t os_get_system_tick(void);
uint64_t os_get_system_tick_freq(void);
void os_sleep_ms(uint32_t ms);
void os_yield(void);
uint32_t os_get_pid(void);
int os_is_process_alive(uint32_t pid);

/* Intrinsecos do compilador: nao dependem do SO. Ficam inline para manter o
 * caminho quente identico ao do Linux (as mesmas funcoes, mesmas assinaturas). */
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

#endif /* CEREZAPC_OS_SYNC_WIN_H */
