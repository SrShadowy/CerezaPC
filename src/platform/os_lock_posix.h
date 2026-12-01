/* CerezaPC Platform Abstraction Layer - Travas da Fase 8.5 (corpo POSIX)
 * Incluido APENAS por os_sync.h no branch POSIX; nao incluir direto.
 * O contrato PE equivalente fica em os_sync_win.h / os_sync_win.c.
 * Budget: <= 150 linhas. */
#ifndef CEREZAPC_OS_LOCK_POSIX_H
#define CEREZAPC_OS_LOCK_POSIX_H

#ifndef CEREZAPC_OS_SYNC_H
#error "inclua os_sync.h, nao os_lock_posix.h"
#endif

/* Trava recursiva (Fase 8.5a): o HLE de nn::fs entra na mesma trava por dentro
 * de chamadas aninhadas. pthread_mutex_t comum trava duas vezes; esta conta as
 * reentradas do mesmo thread. Zerada e estado valido (OS_RMUTEX_INITIALIZER). */
typedef struct {
    os_mutex_t mutex;
    uint64_t owner;
    int depth;
} os_rmutex_t;

#define OS_RMUTEX_INITIALIZER { OS_MUTEX_INITIALIZER, 0, 0 }

static inline uint64_t os_thread_id(void) {
    return (uint64_t)(uintptr_t)pthread_self();
}

static inline void os_rmutex_init(os_rmutex_t *m) {
    os_mutex_init(&m->mutex);
    m->owner = 0;
    m->depth = 0;
}

/* owner e lido sem a trava: so pode valer `self` se este mesmo thread o gravou,
 * entao a leitura atomica basta. depth so e tocado por quem detem a trava. */
static inline void os_rmutex_lock(os_rmutex_t *m) {
    uint64_t self = os_thread_id();
    if (__atomic_load_n(&m->owner, __ATOMIC_RELAXED) == self) {
        m->depth++;
        return;
    }
    os_mutex_lock(&m->mutex);
    __atomic_store_n(&m->owner, self, __ATOMIC_RELAXED);
    m->depth = 1;
}

static inline void os_rmutex_unlock(os_rmutex_t *m) {
    if (--m->depth > 0) {
        return;
    }
    __atomic_store_n(&m->owner, 0, __ATOMIC_RELAXED);
    os_mutex_unlock(&m->mutex);
}

static inline void os_rmutex_destroy(os_rmutex_t *m) {
    os_mutex_destroy(&m->mutex);
}

/* Trava leitura/escrita (Fase 8.5): nnfs_pkz.c protege as tabelas PKZ com
 * varias leituras simultaneas. No PE e um SRWLOCK; no Linux um pthread_rwlock_t. */
typedef pthread_rwlock_t os_rwlock_t;
#define OS_RWLOCK_INITIALIZER PTHREAD_RWLOCK_INITIALIZER

static inline void os_rwlock_init(os_rwlock_t *l) { pthread_rwlock_init(l, NULL); }
static inline void os_rwlock_rdlock(os_rwlock_t *l) { pthread_rwlock_rdlock(l); }
static inline void os_rwlock_wrlock(os_rwlock_t *l) { pthread_rwlock_wrlock(l); }
static inline void os_rwlock_unlock(os_rwlock_t *l) { pthread_rwlock_unlock(l); }
static inline void os_rwlock_destroy(os_rwlock_t *l) { pthread_rwlock_destroy(l); }

#endif /* CEREZAPC_OS_LOCK_POSIX_H */
