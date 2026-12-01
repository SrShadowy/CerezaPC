/* CerezaPC Platform Abstraction Layer - File I/O (contrato Windows/PE)
 * Mesmas funcoes de os_file.h; implementacao em os_file_win.c (Fase 8.4).
 * Zero <windows.h> aqui: o HANDLE viaja como intptr_t, como o fd no POSIX.
 * Budget: <= 150 linhas. */
#ifndef CEREZAPC_OS_FILE_WIN_H
#define CEREZAPC_OS_FILE_WIN_H

#include <stddef.h>
#include <stdint.h>

intptr_t os_file_open(const char *path, int flags);
void os_file_close(intptr_t handle);
int64_t os_file_read(intptr_t handle, void *buf, size_t count);
int64_t os_file_pread(intptr_t handle, void *buf, size_t count, int64_t offset);
int64_t os_file_write(intptr_t handle, const void *buf, size_t count);
int64_t os_file_pwrite(intptr_t handle, const void *buf, size_t count, int64_t offset);
int64_t os_file_size(intptr_t handle);
int64_t os_file_path_size(const char *path);
int os_file_truncate(intptr_t handle, int64_t size);
int os_file_flush(intptr_t handle);
int os_file_exists(const char *path);
int os_dir_exists(const char *path);
int os_path_exists(const char *path);
int os_dir_create(const char *path);
int os_file_delete(const char *path);
int os_dir_delete(const char *path);
int os_file_rename(const char *oldpath, const char *newpath);

#endif /* CEREZAPC_OS_FILE_WIN_H */
