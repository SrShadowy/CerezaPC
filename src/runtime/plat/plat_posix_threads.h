/* Host platform layer, POSIX: threads, waitable handles, critical sections, SRW locks, condition variables, one-time
 * init, fiber-local storage and fibers (plat_posix.c, plat_posix_sync.c). Included only through plat.h. */
#ifndef RECOMP_PLAT_POSIX_THREADS_H
#define RECOMP_PLAT_POSIX_THREADS_H

/* handles: threads, events, semaphores and timers are one waitable object (plat_posix.c) */
HANDLE CreateThread(SECURITY_ATTRIBUTES *sa, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD flags, DWORD *id);
HANDLE GetCurrentThread(void);
DWORD GetCurrentThreadId(void);
DWORD GetThreadId(HANDLE h);
DWORD ResumeThread(HANDLE h);
DWORD SuspendThread(HANDLE h);
BOOL SetThreadPriority(HANDLE h, int prio);
int GetThreadPriority(HANDLE h);
BOOL GetExitCodeThread(HANDLE h, DWORD *code);
HANDLE CreateEventA(SECURITY_ATTRIBUTES *sa, BOOL manual, BOOL initial, LPCSTR name);
BOOL SetEvent(HANDLE h);
BOOL ResetEvent(HANDLE h);
HANDLE CreateSemaphoreA(SECURITY_ATTRIBUTES *sa, LONG initial, LONG max, LPCSTR name);
BOOL ReleaseSemaphore(HANDLE h, LONG n, LONG *prev);
HANDLE CreateWaitableTimerExW(SECURITY_ATTRIBUTES *sa, LPCWSTR name, DWORD flags, DWORD access);
BOOL SetWaitableTimer(HANDLE h, const LARGE_INTEGER *due, LONG period, void *fn, LPVOID arg, BOOL resume);
DWORD WaitForSingleObject(HANDLE h, DWORD ms);
DWORD WaitForMultipleObjects(DWORD n, const HANDLE *h, BOOL all, DWORD ms);
BOOL CloseHandle(HANDLE h);
#define THREAD_PRIORITY_LOWEST (-2)
#define THREAD_PRIORITY_BELOW_NORMAL (-1)
#define THREAD_PRIORITY_NORMAL 0
#define THREAD_PRIORITY_ABOVE_NORMAL 1
#define THREAD_PRIORITY_HIGHEST 2
#define THREAD_PRIORITY_TIME_CRITICAL 15
#define SetThreadPriorityBoost(h, off) TRUE
#define SetThreadAffinityMask(h, m) ((DWORD_PTR)1)   /* shortcut: affinity not applied, port pthread_setaffinity_np if pinning matters */
#define GetCurrentProcessId() ((DWORD)getpid())
#ifdef __APPLE__
#define GetCurrentProcessorNumber() ((DWORD)0)   /* macOS does not say which core a thread is on */
#else
#define GetCurrentProcessorNumber() ((DWORD)sched_getcpu())
#endif

/* critical sections (recursive, as on Windows) and condition variables */
typedef pthread_mutex_t CRITICAL_SECTION;
typedef pthread_cond_t CONDITION_VARIABLE;
#define CONDITION_VARIABLE_INIT PTHREAD_COND_INITIALIZER
void InitializeCriticalSection(CRITICAL_SECTION *cs);
#define InitializeCriticalSectionAndSpinCount(cs, n) (InitializeCriticalSection(cs), TRUE)
#define EnterCriticalSection(cs) pthread_mutex_lock(cs)
#define LeaveCriticalSection(cs) pthread_mutex_unlock(cs)
#define TryEnterCriticalSection(cs) (pthread_mutex_trylock(cs) == 0)
#define DeleteCriticalSection(cs) pthread_mutex_destroy(cs)
#define InitializeConditionVariable(cv) pthread_cond_init((cv), NULL)
#define WakeConditionVariable(cv) pthread_cond_signal(cv)
#define WakeAllConditionVariable(cv) pthread_cond_broadcast(cv)
BOOL SleepConditionVariableCS(CONDITION_VARIABLE *cv, CRITICAL_SECTION *cs, DWORD ms);
typedef struct { volatile int done; } INIT_ONCE;
#define INIT_ONCE_STATIC_INIT {0}
typedef INIT_ONCE *PINIT_ONCE;
BOOL InitOnceExecuteOnce(INIT_ONCE *once, BOOL (*fn)(INIT_ONCE *, PVOID, PVOID *), PVOID param, PVOID *ctx);

/* SRW locks: a mutex, because SleepConditionVariableSRW waits on them (a pthread condvar needs a mutex); shared
 * acquisitions are exclusive, which is stricter and so still correct */
typedef pthread_mutex_t SRWLOCK;
#define SRWLOCK_INIT PTHREAD_MUTEX_INITIALIZER
#define InitializeSRWLock(l)           pthread_mutex_init((l), NULL)
#define AcquireSRWLockExclusive(l)     pthread_mutex_lock(l)
#define ReleaseSRWLockExclusive(l)     pthread_mutex_unlock(l)
#define TryAcquireSRWLockExclusive(l)  (pthread_mutex_trylock(l) == 0)
#define AcquireSRWLockShared(l)        pthread_mutex_lock(l)
#define ReleaseSRWLockShared(l)        pthread_mutex_unlock(l)
BOOL SleepConditionVariableSRW(CONDITION_VARIABLE *cv, SRWLOCK *l, DWORD ms, ULONG flags);

/* fiber-local storage (destructor at thread exit) and fibers (ucontext) */
#define FLS_OUT_OF_INDEXES 0xFFFFFFFFu
DWORD FlsAlloc(void (*dtor)(PVOID));
#define FlsSetValue(k, v) (pthread_setspecific((pthread_key_t)(k), (v)) == 0)
#define FlsGetValue(k) pthread_getspecific((pthread_key_t)(k))
LPVOID ConvertThreadToFiber(LPVOID arg);
LPVOID CreateFiberEx(SIZE_T commit, SIZE_T reserve, DWORD flags, LPFIBER_START_ROUTINE fn, LPVOID arg);
void SwitchToFiber(LPVOID fiber);
void DeleteFiber(LPVOID fiber);

/* shortcut: a named mutex is one of this process only (the save commit lock; one game runs at a time) */
HANDLE CreateMutexA(SECURITY_ATTRIBUTES *sa, BOOL owned, LPCSTR name);
BOOL ReleaseMutex(HANDLE h);

#endif
