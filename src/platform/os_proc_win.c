/* CerezaPC Platform Abstraction Layer - Processo e ambiente (backend Win32)
 *
 * Fase 8.1: implementa os_proc.h sem vazar <windows.h> para os modulos HLE.
 * Budget: <= 150 linhas.
 */
#ifdef _WIN32
#include <stdio.h>                  /* FILE, _fileno/_commit (os_stdio_sync) */
#include <io.h>                     /* _commit */
#include <windows.h>
#include <string.h>

#include "os_proc.h"

/* O CRT mingw nao expoe POSIX setenv(); _putenv_s e o equivalente e usa o
 * mesmo ambiente que getenv() do processo. */
int os_setenv(const char *name, const char *value, int overwrite) {
    if (!name || !value) {
        return -1;
    }
    if (!overwrite && getenv(name)) {
        return 0;
    }
    return _putenv_s(name, value) == 0 ? 0 : -1;
}

void os_system_name(char *out, size_t size) {
    if (!out || !size) {
        return;
    }
    strncpy(out, "Windows", size - 1);
    out[size - 1] = '\0';
}

/* Prioridade de thread (nao de processo): os workers de pipeline/shader
 * ficam abaixo das threads do jogo, como o nice(5) do Linux. */
int os_worker_below_normal(void) {
    return SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL) ? 0 : -1;
}

/* GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) em vez de
 * GetSystemInfo().dwNumberOfProcessors, que so enxerga o primeiro grupo
 * (64 CPUs) em maquinas grandes. */
int os_cpu_count(void) {
    DWORD count = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    return count > 0 ? (int)count : 1;
}

/* _commit(fileno(f)) e o equivalente mingw de fsync; o fd vem do proprio CRT,
 * sem handle do Win32 (io.h ja e incluido por stdio.h). */
int os_stdio_sync(void *file) {
    if (!file) {
        return -1;
    }
    return _commit(_fileno((FILE *)file)) == 0 ? 0 : -1;
}

int os_self_exe_path(char *out, size_t size) {
    if (!out || size < 2) {
        return -1;
    }
    DWORD n = GetModuleFileNameA(NULL, out, (DWORD)size);
    if (n == 0 || n >= (DWORD)size) {
        out[0] = '\0';
        return -1;
    }
    return 0;
}

int os_resolve_path(const char *in, char *out, size_t size) {
    if (!in || !out) {
        return -1;
    }
    return _fullpath(out, in, size) != NULL ? 0 : -1;
}

#endif /* _WIN32 */
