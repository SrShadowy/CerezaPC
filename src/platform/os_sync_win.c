/* CerezaPC Platform Abstraction Layer - Synchronization (backend Windows/PE)
 * Implementacao Win32 do contrato de os_sync.h. Compilada SOMENTE no alvo
 * --windows (build_game.py adiciona os arquivos _win.c ao step_runtime).
 * SRWLOCK / CONDITION_VARIABLE moram aqui, dentro do tipo opaco do header.
 * Regra 5.5: <windows.h> fica AQUI, nunca nos modulos HLE. */
#include "os_sync.h"

#ifdef _WIN32

#include <windows.h>

/* O tipo opaco de os_sync_win.h tem alinhamento 16 e 64 bytes: SRWLOCK e
   CONDITION_VARIABLE cabem com folga. O runtime compila com
   -fno-strict-aliasing, entao o cast abaixo e seguro. */
#define MUTEX_PTR(m) ((SRWLOCK *)(void *)((m)->bytes))
#define COND_PTR(c)  ((CONDITION_VARIABLE *)(void *)((c)->bytes))

void os_mutex_init(os_mutex_t *m) {
    InitializeSRWLock(MUTEX_PTR(m));
}

void os_mutex_lock(os_mutex_t *m) {
    AcquireSRWLockExclusive(MUTEX_PTR(m));
}

int os_mutex_trylock(os_mutex_t *m) {
    return TryAcquireSRWLockExclusive(MUTEX_PTR(m)) ? 1 : 0;
}

void os_mutex_unlock(os_mutex_t *m) {
    ReleaseSRWLockExclusive(MUTEX_PTR(m));
}

void os_mutex_destroy(os_mutex_t *m) {
    /* SRWLOCK nao exige destruicao; manter a funcao preserva o contrato. */
    (void)m;
}

void os_cond_init(os_cond_t *cv) {
    InitializeConditionVariable(COND_PTR(cv));
}

void os_cond_wait(os_cond_t *cv, os_mutex_t *m) {
    SleepConditionVariableSRW(COND_PTR(cv), MUTEX_PTR(m), INFINITE, 0);
}

int os_cond_timedwait_ms(os_cond_t *cv, os_mutex_t *m, uint32_t ms) {
    BOOL signaled = SleepConditionVariableSRW(COND_PTR(cv), MUTEX_PTR(m),
                                              (DWORD)ms, 0);
    return signaled ? 0 : -1;
}

void os_cond_signal(os_cond_t *cv) {
    WakeConditionVariable(COND_PTR(cv));
}

void os_cond_broadcast(os_cond_t *cv) {
    WakeAllConditionVariable(COND_PTR(cv));
}

void os_cond_destroy(os_cond_t *cv) {
    /* CONDITION_VARIABLE nao exige destruicao. */
    (void)cv;
}

/* Trava recursiva (Fase 8.5a): SRWLOCK + dono + profundidade, o mesmo
 * algoritmo de os_sync.h no Linux. Tudo zerado e estado valido (SRWLOCK_INIT
 * e 0), entao OS_RMUTEX_INITIALIZER funciona em estaticos como nnfs.c:18 sem
 * os_rmutex_init(). Uma CRITICAL_SECTION zerada NAO e valida: o primeiro
 * fs_lock() do jogo travaria para sempre. */
typedef struct {
    SRWLOCK lock;
    volatile LONG64 owner;      /* GetCurrentThreadId(); 0 = livre (nenhum thread tem id 0) */
    LONG depth;                 /* so tocado por quem detem a trava */
} RMutexWin;

_Static_assert(sizeof(RMutexWin) <= sizeof(((os_rmutex_t *)0)->bytes), "os_rmutex_t pequeno demais");
#define RMTX(m) ((RMutexWin *)(void *)((m)->bytes))

uint64_t os_thread_id(void) {
    return (uint64_t)GetCurrentThreadId();
}

void os_rmutex_init(os_rmutex_t *m) {
    ZeroMemory(m, sizeof *m);
}

void os_rmutex_lock(os_rmutex_t *m) {
    RMutexWin *r = RMTX(m);
    LONG64 self = (LONG64)GetCurrentThreadId();
    if (InterlockedCompareExchange64(&r->owner, 0, 0) == self) {
        r->depth++;
        return;
    }
    AcquireSRWLockExclusive(&r->lock);
    InterlockedExchange64(&r->owner, self);
    r->depth = 1;
}

void os_rmutex_unlock(os_rmutex_t *m) {
    RMutexWin *r = RMTX(m);
    if (--r->depth > 0) {
        return;
    }
    InterlockedExchange64(&r->owner, 0);
    ReleaseSRWLockExclusive(&r->lock);
}

void os_rmutex_destroy(os_rmutex_t *m) {
    /* SRWLOCK nao exige destruicao. */
    (void)m;
}

/* SRWLOCK. Como no plat.h do alvo Linux ("shared acquisitions are exclusive,
 * which is stricter and so still correct"), o PE tambem trata rdlock como
 * exclusivo: um leitor por vez. O codigo de nnfs_pkz.c nunca pega a trava duas
 * vezes no mesmo thread (pkz_open_of solta antes de devolver o ponteiro), entao
 * a exclusividade e mais lenta apenas em teoria, nunca um deadlock. */
#define RWLOCK_PTR(l) ((SRWLOCK *)(void *)((l)->bytes))

void os_rwlock_init(os_rwlock_t *l) {
    InitializeSRWLock(RWLOCK_PTR(l));
}

void os_rwlock_rdlock(os_rwlock_t *l) {
    AcquireSRWLockExclusive(RWLOCK_PTR(l));
}

void os_rwlock_wrlock(os_rwlock_t *l) {
    AcquireSRWLockExclusive(RWLOCK_PTR(l));
}

void os_rwlock_unlock(os_rwlock_t *l) {
    ReleaseSRWLockExclusive(RWLOCK_PTR(l));
}

void os_rwlock_destroy(os_rwlock_t *l) {
    /* SRWLOCK nao exige destruicao. */
    (void)l;
}

uint64_t os_get_system_tick(void) {
    LARGE_INTEGER counter;
    LARGE_INTEGER freq;
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) {
        return 0;
    }
    if (!QueryPerformanceCounter(&counter)) {
        return 0;
    }
    uint64_t seconds = (uint64_t)(counter.QuadPart / freq.QuadPart);
    uint64_t rest = (uint64_t)(counter.QuadPart % freq.QuadPart);
    return seconds * OS_TICK_HZ + (rest * OS_TICK_HZ) / (uint64_t)freq.QuadPart;
}

uint64_t os_get_system_tick_freq(void) {
    return OS_TICK_HZ;
}

void os_sleep_ms(uint32_t ms) {
    Sleep((DWORD)ms);
}

void os_yield(void) {
    SwitchToThread();
}

uint32_t os_get_pid(void) {
    return (uint32_t)GetCurrentProcessId();
}

int os_is_process_alive(uint32_t pid) {
    if (pid == 0) {
        return 0;
    }
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                             (DWORD)pid);
    if (proc == NULL) {
        /* Acesso negado significa que o processo existe, mas nao e nosso. */
        return GetLastError() == ERROR_ACCESS_DENIED ? 1 : 0;
    }
    DWORD code = 0;
    int alive = GetExitCodeProcess(proc, &code) && code == STILL_ACTIVE;
    CloseHandle(proc);
    return alive ? 1 : 0;
}

#endif /* _WIN32 */
