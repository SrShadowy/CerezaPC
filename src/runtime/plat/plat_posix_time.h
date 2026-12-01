/* Host platform layer, POSIX: QueryPerformanceCounter (nanoseconds), tick counts, Sleep, wall-clock time and the
 * CRT's 64-bit time names. Included only through plat.h. */
#ifndef RECOMP_PLAT_POSIX_TIME_H
#define RECOMP_PLAT_POSIX_TIME_H

/* time: QueryPerformanceCounter in nanoseconds */
static inline int QueryPerformanceCounter(LARGE_INTEGER *t) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    t->QuadPart = (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
    return 1;
}
static inline int QueryPerformanceFrequency(LARGE_INTEGER *f) { f->QuadPart = 1000000000; return 1; }
static inline uint64_t GetTickCount64(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000; }
#define GetTickCount() ((DWORD)GetTickCount64())
static inline void Sleep(DWORD ms) {
    if (!ms) { sched_yield(); return; }   /* Sleep(0) gives up the time slice */
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000 };
    while (nanosleep(&ts, &ts) && errno == EINTR) {}
}
#define SwitchToThread() (sched_yield(), 1)

/* wall clock */
void GetSystemTimeAsFileTime(FILETIME *ft);
typedef struct { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; } SYSTEMTIME;
void GetLocalTime(SYSTEMTIME *st);
void GetSystemTime(SYSTEMTIME *st);
typedef int64_t __time64_t;
#define _time64(t) ((__time64_t)time(t))
#define _mkgmtime64(tm) ((__time64_t)timegm(tm))
#define _gmtime64_s(out, t) (gmtime_r((const time_t *)(t), (out)) ? 0 : 22)
#define _localtime64_s(out, t) (localtime_r((const time_t *)(t), (out)) ? 0 : 22)

#endif
