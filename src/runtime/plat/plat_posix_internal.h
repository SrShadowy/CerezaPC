#ifndef PLAT_POSIX_INTERNAL_H
#define PLAT_POSIX_INTERNAL_H

#ifndef _WIN32
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "plat.h"
#include "posix/win32_absent.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach-o/dyld.h>
#include <pthread/qos.h>
#define st_mtim st_mtimespec
#define st_atim st_atimespec
#define st_ctim st_ctimespec
extern void *__dso_handle;
#define SELF_MODULE ((HMODULE)&__dso_handle)
#else
#include <sys/syscall.h>
extern const char __ehdr_start __attribute__((visibility("hidden")));
#define SELF_MODULE ((HMODULE)&__ehdr_start)
#endif

enum { H_THREAD = 1, H_EVENT, H_SEM, H_TIMER, H_FILE, H_FIND, H_MAP };

typedef struct PH {
    int kind, refs;
    pthread_mutex_t m;
    pthread_cond_t cv;                 /* CLOCK_MONOTONIC */
    int signaled, manual, suspended;
    LONG count, max;
    int64_t due;                       /* timer: monotonic ns, 0 = not set */
    LPTHREAD_START_ROUTINE fn;
    void *arg;
    DWORD code;
    volatile pid_t tid;
    int fd;                            /* file, mapping: the descriptor */
    DIR *dir;                          /* find: the folder being listed and the name pattern */
    char *dir_path, *pattern;
} PH;

#define PSEUDO_THREAD ((HANDLE)(intptr_t)-2)

int64_t plat_mono_ns(void);
struct timespec plat_ns_to_ts(int64_t ns);
struct timespec plat_realtime_after(DWORD ms);
DWORD plat_self_tid(void);

PH *plat_ph_new(int kind, int refs);
void plat_ph_wait_until(PH *h, int64_t until);
void plat_ph_release(PH *h);
int plat_file_fd(HANDLE h);

DWORD plat_err_from_errno(int e);
void plat_fail_errno(void);
void plat_ok_error(void);
void plat_set_last_error(DWORD err);

#ifdef __APPLE__
void plat_ww_touch(uintptr_t a, size_t n);
#endif

#endif
#endif
