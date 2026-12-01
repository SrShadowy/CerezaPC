/* CerezaPC Platform Abstraction Layer - File I/O
 * Pure POSIX implementation for Linux First runtime.
 * Budget: <= 150 lines. Strict cleanroom: zero <windows.h> leakage. */
#ifndef CEREZAPC_OS_FILE_H
#define CEREZAPC_OS_FILE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#ifndef _WIN32
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#endif

#define OS_INVALID_FILE ((intptr_t)-1)

enum {
    OS_FILE_READ     = 0x01,
    OS_FILE_WRITE    = 0x02,
    OS_FILE_CREATE   = 0x04,
    OS_FILE_TRUNCATE = 0x08,
    OS_FILE_APPEND   = 0x10
};

#ifdef _WIN32
/* Fase 8.4: mesmo contrato, implementacao isolada em os_file_win.c. */
#include "os_file_win.h"
#else
static inline intptr_t os_file_open(const char *path, int flags) {
    if (!path || !path[0]) return OS_INVALID_FILE;
    int oflags = 0;
    if ((flags & OS_FILE_READ) && (flags & OS_FILE_WRITE)) oflags = O_RDWR;
    else if (flags & OS_FILE_WRITE) oflags = O_WRONLY;
    else oflags = O_RDONLY;

    if (flags & OS_FILE_CREATE) oflags |= O_CREAT;
    if (flags & OS_FILE_TRUNCATE) oflags |= O_TRUNC;
    if (flags & OS_FILE_APPEND) oflags |= O_APPEND;

    int fd = open(path, oflags, 0666);
    return fd >= 0 ? (intptr_t)fd : OS_INVALID_FILE;
}

static inline void os_file_close(intptr_t handle) {
    if (handle != OS_INVALID_FILE && handle >= 0) {
        close((int)handle);
    }
}

static inline int64_t os_file_read(intptr_t handle, void *buf, size_t count) {
    if (handle == OS_INVALID_FILE || !buf) return -1;
    ssize_t ret = read((int)handle, buf, count);
    return ret >= 0 ? (int64_t)ret : -1;
}

static inline int64_t os_file_pread(intptr_t handle, void *buf, size_t count, int64_t offset) {
    if (handle == OS_INVALID_FILE || !buf || offset < 0) return -1;
    ssize_t ret = pread((int)handle, buf, count, (off_t)offset);
    return ret >= 0 ? (int64_t)ret : -1;
}

static inline int64_t os_file_write(intptr_t handle, const void *buf, size_t count) {
    if (handle == OS_INVALID_FILE || !buf) return -1;
    ssize_t ret = write((int)handle, buf, count);
    return ret >= 0 ? (int64_t)ret : -1;
}

static inline int64_t os_file_pwrite(intptr_t handle, const void *buf, size_t count, int64_t offset) {
    if (handle == OS_INVALID_FILE || !buf || offset < 0) return -1;
    ssize_t ret = pwrite((int)handle, buf, count, (off_t)offset);
    return ret >= 0 ? (int64_t)ret : -1;
}

static inline int64_t os_file_size(intptr_t handle) {
    if (handle == OS_INVALID_FILE) return -1;
    struct stat st;
    if (fstat((int)handle, &st) != 0) return -1;
    return (int64_t)st.st_size;
}

static inline int64_t os_file_path_size(const char *path) {
    if (!path) return -1;
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    return (int64_t)st.st_size;
}

static inline int os_file_truncate(intptr_t handle, int64_t size) {
    if (handle == OS_INVALID_FILE || size < 0) return -1;
    return ftruncate((int)handle, (off_t)size) == 0 ? 0 : -1;
}

static inline int os_file_flush(intptr_t handle) {
    if (handle == OS_INVALID_FILE) return -1;
    return fsync((int)handle) == 0 ? 0 : -1;
}

static inline int os_file_exists(const char *path) {
    if (!path) return 0;
    struct stat st;
    return (stat(path, &st) == 0 && !S_ISDIR(st.st_mode)) ? 1 : 0;
}

static inline int os_dir_exists(const char *path) {
    if (!path) return 0;
    struct stat st;
    return (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) ? 1 : 0;
}

static inline int os_path_exists(const char *path) {
    if (!path) return 0;
    struct stat st;
    return stat(path, &st) == 0 ? 1 : 0;
}

static inline int os_dir_create(const char *path) {
    if (!path) return -1;
    if (mkdir(path, 0777) == 0) return 0;
    if (errno == EEXIST) return 0;
    return -1;
}

static inline int os_file_delete(const char *path) {
    if (!path) return -1;
    return unlink(path) == 0 ? 0 : -1;
}

static inline int os_dir_delete(const char *path) {
    if (!path) return -1;
    return rmdir(path) == 0 ? 0 : -1;
}

static inline int os_file_rename(const char *oldpath, const char *newpath) {
    if (!oldpath || !newpath) return -1;
    return rename(oldpath, newpath) == 0 ? 0 : -1;
}

#endif /* _WIN32 */

#endif /* CEREZAPC_OS_FILE_H */
