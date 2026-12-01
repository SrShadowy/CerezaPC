/* Guest-memory contract between plat_posix_mem.c (the Win32 calls and the region table, the same on every POSIX
 * system) and the one OS back end built with it:
 *   plat_posix_mem_linux.c   Linux: mmap MAP_FIXED_NOREPLACE, write watch by userfaultfd + PAGEMAP_SCAN, /proc/self/maps
 *   plat_posix_mem_apple.c   macOS: Mach for fixed addresses and regions, write watch by write faults (16 KB pages)
 * Included only by those three files. */
#ifndef PLAT_POSIX_MEM_INTERNAL_H
#define PLAT_POSIX_MEM_INTERNAL_H

#include "plat_posix_internal.h"

/* plat_posix_mem.c: the lock of the region table (macOS also guards its guest space and write-watch set with it) and
 * the write-watch state of a range: 0 not watched, 1 tracked, 2 watched but untracked */
extern pthread_mutex_t plat_mem_lock;
int plat_mem_ww_of(uintptr_t a, size_t n);

/* back end: memory */
void *plat_mem_map(void *addr, size_t size, int prot);      /* addr NULL = anywhere; MAP_FAILED when it cannot */
BOOL plat_mem_decommit(uintptr_t a, size_t n);              /* the pages read as zero again and are inaccessible */

/* back end: write watch (MEM_WRITE_WATCH / GetWriteWatch) */
int plat_ww_start(uintptr_t p, size_t size);                /* 1 = tracked from now on */
void plat_ww_stop(uintptr_t base);                          /* the region is being freed */
int plat_ww_protect(uintptr_t a, size_t n);                 /* forget writes so far; 1 = done */
int plat_ww_rearm(uintptr_t a, size_t n, int prot);         /* commit inside a tracked region; 1 = done here */
int plat_ww_unprotect(uintptr_t a, size_t n, int prot);     /* VirtualProtect inside a tracked region; 1 = done here */
/* the written pages of [start, end) into addrs (at most cap), *n = how many; 1 = tracked, 0 = count every page */
int plat_ww_collect(uintptr_t start, uintptr_t end, int reset, PVOID *addrs, ULONG_PTR cap, ULONG_PTR *n);

#endif
