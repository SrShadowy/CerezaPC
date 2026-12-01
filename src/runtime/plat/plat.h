/* Host platform layer (Linux port, step 1; macOS on Apple silicon follows Linux, its differences under __APPLE__).
 *
 * Windows: <windows.h> plus thin wrappers that make exactly the calls the runtime made before, so the Windows build
 * does not change. Linux: the same Win32 names for the simple things the runtime uses everywhere (integer types,
 * Interlocked*, SRW locks, QueryPerformanceCounter, Sleep, _aligned_malloc), so those call sites need no edits, and
 * plat_* functions for guest memory, whose reserve/commit model differs. Only what the call sites use is here.
 *
 * This file only picks the platform; each part lives in its own header, included here and nowhere else:
 *   plat_win32.h          Windows: <windows.h> and the plat_* memory wrappers over VirtualAlloc
 *   plat_posix_types.h    POSIX: system headers, Win32 base types and constants
 *   plat_posix_memory.h   POSIX: VirtualAlloc & co. (plat_posix_mem*.c) and plat_* over mmap
 *   plat_posix_atomic.h   POSIX: Interlocked*, MemoryBarrier, YieldProcessor
 *   plat_posix_threads.h  POSIX: threads, handles, critical sections, SRW, condvars, fibers
 *   plat_posix_time.h     POSIX: QueryPerformanceCounter, Sleep, GetTickCount, SYSTEMTIME
 *   plat_posix_files.h    POSIX: files, directories, mappings, Windows-style paths, fopen
 *   plat_posix_process.h  POSIX: modules, ExitProcess, Windows-only diagnostics (fail cleanly)
 *   plat_posix_crt.h      POSIX: MSVC CRT names (_stricmp, _aligned_malloc, ...) */
#ifndef RECOMP_PLAT_H
#define RECOMP_PLAT_H

#include <stddef.h>
#include <stdint.h>

enum { PLAT_NONE, PLAT_RO, PLAT_RW };

#ifdef _WIN32
#include "plat_win32.h"
#else /* POSIX (Linux, macOS); order matters: types first, then each part that uses them */
#include "plat_posix_types.h"
#include "plat_posix_memory.h"
#include "plat_posix_atomic.h"
#include "plat_posix_threads.h"
#include "plat_posix_time.h"
#include "plat_posix_files.h"
#include "plat_posix_process.h"
#include "plat_posix_crt.h"
#endif

#endif
