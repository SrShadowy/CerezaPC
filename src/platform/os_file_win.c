/* CerezaPC Platform Abstraction Layer - File I/O (backend Windows/PE)
 * Implementacao Win32 do contrato de os_file.h. Compilada SOMENTE no alvo
 * --windows (build_game.py adiciona os arquivos _win.c ao step_runtime).
 * O .c passa do orcamento do .h: CreateFileW, OVERLAPPED para pread/pwrite e
 * a conversao UTF-8 -> UTF-16 precisam de mais linhas (Fase 8.4).
 * Regra 5.5: <windows.h> fica AQUI, nunca nos modulos HLE. */
#include "os_file.h"

#ifdef _WIN32

#include <windows.h>
#include <string.h>

#define OS_WIN_WIDE_MAX 4096

/* shortcut: caminho limitado a 4096 wchar (sem prefixo \\?\ para long paths);
   remover quando algum RomFS de usuario tiver caminhos maiores que isso. */
static int to_wide(const char *path, wchar_t *out, size_t cap) {
    if (!path || !path[0] || !out || cap == 0) {
        return 0;
    }
    int written = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                     path, -1, out, (int)cap);
    return written > 0;
}

static DWORD access_from_flags(int flags) {
    DWORD access = 0;
    if (flags & OS_FILE_READ) {
        access |= GENERIC_READ;
    }
    if (flags & OS_FILE_WRITE) {
        access |= (flags & OS_FILE_APPEND) ? FILE_APPEND_DATA : GENERIC_WRITE;
    }
    return access;
}

static DWORD creation_from_flags(int flags) {
    if (flags & OS_FILE_CREATE) {
        return (flags & OS_FILE_TRUNCATE) ? CREATE_ALWAYS : OPEN_ALWAYS;
    }
    if (flags & OS_FILE_TRUNCATE) {
        return TRUNCATE_EXISTING;
    }
    return OPEN_EXISTING;
}

intptr_t os_file_open(const char *path, int flags) {
    wchar_t wide[OS_WIN_WIDE_MAX];
    if (!path || !path[0]) {
        return OS_INVALID_FILE;
    }
    if (!to_wide(path, wide, OS_WIN_WIDE_MAX)) {
        return OS_INVALID_FILE;
    }
    HANDLE handle = CreateFileW(
        wide,
        access_from_flags(flags),
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        creation_from_flags(flags),
        FILE_ATTRIBUTE_NORMAL,
        NULL);
    if (handle == INVALID_HANDLE_VALUE || handle == NULL) {
        return OS_INVALID_FILE;
    }
    return (intptr_t)handle;
}

void os_file_close(intptr_t handle) {
    if (handle != OS_INVALID_FILE) {
        CloseHandle((HANDLE)(intptr_t)handle);
    }
}

/* Leitura/escrita com deslocamento explicito: num handle sincrono o OVERLAPPED
   fornece Offset/OffsetHigh sem exigir FILE_FLAG_OVERLAPPED (pread/pwrite). */
static int64_t transfer(intptr_t handle, void *buf, size_t count,
                        int64_t offset, int at_offset, int writing) {
    if (handle == OS_INVALID_FILE || !buf) {
        return -1;
    }
    if (count > (size_t)MAXDWORD) {
        count = (size_t)MAXDWORD;
    }

    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    if (at_offset) {
        LARGE_INTEGER pos;
        pos.QuadPart = offset;
        ov.Offset = pos.LowPart;
        ov.OffsetHigh = pos.HighPart;
    }

    DWORD moved = 0;
    BOOL ok;
    HANDLE native = (HANDLE)(intptr_t)handle;
    OVERLAPPED *arg = at_offset ? &ov : NULL;
    if (writing) {
        ok = WriteFile(native, buf, (DWORD)count, &moved, arg);
    } else {
        ok = ReadFile(native, buf, (DWORD)count, &moved, arg);
    }
    return ok ? (int64_t)moved : -1;
}

int64_t os_file_read(intptr_t handle, void *buf, size_t count) {
    return transfer(handle, buf, count, 0, 0, 0);
}

int64_t os_file_pread(intptr_t handle, void *buf, size_t count, int64_t offset) {
    if (offset < 0) {
        return -1;
    }
    return transfer(handle, buf, count, offset, 1, 0);
}

int64_t os_file_write(intptr_t handle, const void *buf, size_t count) {
    return transfer(handle, (void *)buf, count, 0, 0, 1);
}

int64_t os_file_pwrite(intptr_t handle, const void *buf, size_t count, int64_t offset) {
    if (offset < 0) {
        return -1;
    }
    return transfer(handle, (void *)buf, count, offset, 1, 1);
}

int64_t os_file_size(intptr_t handle) {
    if (handle == OS_INVALID_FILE) {
        return -1;
    }
    LARGE_INTEGER size;
    if (!GetFileSizeEx((HANDLE)(intptr_t)handle, &size)) {
        return -1;
    }
    return (int64_t)size.QuadPart;
}

int64_t os_file_path_size(const char *path) {
    wchar_t wide[OS_WIN_WIDE_MAX];
    if (!to_wide(path, wide, OS_WIN_WIDE_MAX)) {
        return -1;
    }
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExW(wide, GetFileExInfoStandard, &data)) {
        return -1;
    }
    return ((int64_t)data.nFileSizeHigh << 32) | (int64_t)data.nFileSizeLow;
}

int os_file_truncate(intptr_t handle, int64_t size) {
    if (handle == OS_INVALID_FILE || size < 0) {
        return -1;
    }
    HANDLE native = (HANDLE)(intptr_t)handle;
    LARGE_INTEGER pos;
    pos.QuadPart = size;
    if (!SetFilePointerEx(native, pos, NULL, FILE_BEGIN)) {
        return -1;
    }
    return SetEndOfFile(native) ? 0 : -1;
}

int os_file_flush(intptr_t handle) {
    if (handle == OS_INVALID_FILE) {
        return -1;
    }
    return FlushFileBuffers((HANDLE)(intptr_t)handle) ? 0 : -1;
}

static DWORD path_attributes(const char *path) {
    wchar_t wide[OS_WIN_WIDE_MAX];
    if (!to_wide(path, wide, OS_WIN_WIDE_MAX)) {
        return INVALID_FILE_ATTRIBUTES;
    }
    return GetFileAttributesW(wide);
}

int os_file_exists(const char *path) {
    DWORD attr = path_attributes(path);
    return (attr != INVALID_FILE_ATTRIBUTES
            && !(attr & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
}

int os_dir_exists(const char *path) {
    DWORD attr = path_attributes(path);
    return (attr != INVALID_FILE_ATTRIBUTES
            && (attr & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
}

int os_path_exists(const char *path) {
    return path_attributes(path) != INVALID_FILE_ATTRIBUTES ? 1 : 0;
}

int os_dir_create(const char *path) {
    wchar_t wide[OS_WIN_WIDE_MAX];
    if (!to_wide(path, wide, OS_WIN_WIDE_MAX)) {
        return -1;
    }
    if (CreateDirectoryW(wide, NULL)) {
        return 0;
    }
    return GetLastError() == ERROR_ALREADY_EXISTS ? 0 : -1;
}

int os_file_delete(const char *path) {
    wchar_t wide[OS_WIN_WIDE_MAX];
    if (!to_wide(path, wide, OS_WIN_WIDE_MAX)) {
        return -1;
    }
    return DeleteFileW(wide) ? 0 : -1;
}

int os_dir_delete(const char *path) {
    wchar_t wide[OS_WIN_WIDE_MAX];
    if (!to_wide(path, wide, OS_WIN_WIDE_MAX)) {
        return -1;
    }
    return RemoveDirectoryW(wide) ? 0 : -1;
}

int os_file_rename(const char *oldpath, const char *newpath) {
    wchar_t old_wide[OS_WIN_WIDE_MAX];
    wchar_t new_wide[OS_WIN_WIDE_MAX];
    if (!to_wide(oldpath, old_wide, OS_WIN_WIDE_MAX)) {
        return -1;
    }
    if (!to_wide(newpath, new_wide, OS_WIN_WIDE_MAX)) {
        return -1;
    }
    return MoveFileExW(old_wide, new_wide, MOVEFILE_REPLACE_EXISTING) ? 0 : -1;
}

#endif /* _WIN32 */
