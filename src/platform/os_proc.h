/* CerezaPC Platform Abstraction Layer - Processo e ambiente (Fase 8.1)
 *
 * Contraparte de os_file.h / os_sync.h: as primitivas POSIX que o CRT do
 * mingw-w64 nao declara (setenv, uname) e a contagem de CPUs do host. O corpo
 * POSIX fica no .h (inline); o corpo Win32 fica em os_proc_win.c, com
 * <windows.h> confinado ao .c (AGENTS.md, Regra 5.5).
 *
 * Budget: <= 150 linhas.
 */
#ifndef CEREZAPC_OS_PROC_H
#define CEREZAPC_OS_PROC_H

#include <stddef.h>

#ifdef _WIN32

/* Mesma semantica de setenv(3): overwrite == 0 so define se ainda nao existir.
 * 0 ok, -1 erro. */
int os_setenv(const char *name, const char *value, int overwrite);

/* uname().sysname: "Windows" no backend Win32. Copia no maximo `size` bytes. */
void os_system_name(char *out, size_t size);

/* CPUs logicas disponiveis (sysconf(_SC_NPROCESSORS_ONLN) no Linux). Nunca
 * devolve 0: o chamador divide por esse valor para dimensionar workers. */
int os_cpu_count(void);

/* Descarrega um FILE* para o disco: fsync(fileno(f)) no Linux, _commit no PE
 * (o CRT mingw nao tem fsync). 0 ok, -1 erro. */
int os_stdio_sync(void *file);

/* Caminho absoluto do executavel em execucao: readlink("/proc/self/exe") no
 * Linux, GetModuleFileNameA no PE. Copia no maximo `size` bytes; 0 ok. */
int os_self_exe_path(char *out, size_t size);

/* Normaliza um caminho (realpath no Linux, _fullpath no PE). 0 ok. */
int os_resolve_path(const char *in, char *out, size_t size);

/* nice(): ajuste de prioridade dos workers. O PE usa
 * SetThreadPriority(THREAD_PRIORITY_BELOW_NORMAL): o ajuste e por thread. */
int os_worker_below_normal(void);

#else /* POSIX */

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/utsname.h>
#include <unistd.h>

static inline int os_setenv(const char *name, const char *value, int overwrite) {
    return setenv(name, value, overwrite);
}

static inline void os_system_name(char *out, size_t size) {
    struct utsname u;
    const char *name = uname(&u) == 0 ? u.sysname : "Linux";
    if (out && size) {
        strncpy(out, name, size - 1);
        out[size - 1] = '\0';
    }
}

static inline int os_cpu_count(void) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int)n : 1;
}

static inline int os_stdio_sync(void *file) {
    return fsync(fileno((FILE *)file)) == 0 ? 0 : -1;
}

static inline int os_self_exe_path(char *out, size_t size) {
    if (!out || size < 2) {
        return -1;
    }
    ssize_t len = readlink("/proc/self/exe", out, size - 1);
    if (len <= 0) {
        out[0] = '\0';
        return -1;
    }
    out[len] = '\0';
    return 0;
}

static inline int os_resolve_path(const char *in, char *out, size_t size) {
    if (!in || !out) {
        return -1;
    }
    return realpath(in, out) != NULL ? 0 : -1;
}

static inline int os_worker_below_normal(void) {
    return nice(5);
}

#endif /* _WIN32 */

#endif /* CEREZAPC_OS_PROC_H */
