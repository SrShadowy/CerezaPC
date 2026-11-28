#ifndef _WIN32
#include "plat_posix_internal.h"
#include <fnmatch.h>
#include <locale.h>
#include <wchar.h>

#undef fopen
const char *plat_path(const char *in, char *out, size_t n) {
    snprintf(out, n, "%s", in);
    for (char *p = out; *p; p++) if (*p == '\\') *p = '/';
    if (!out[0] || access(out, F_OK) == 0) return out;
    /* not there as written: walk it, and replace each component that is missing by the one that matches without case */
    char done[4096];
    size_t len = 0;
    const char *p = out;
    if (*p == '/') {
        done[len++] = '/';
        while (*p == '/') p++;
    }
    done[len] = 0;
    while (*p) {
        const char *end = strchr(p, '/');
        size_t k = end ? (size_t)(end - p) : strlen(p);
        char comp[256], probe[4096];
        snprintf(comp, sizeof comp, "%.*s", (int)k, p);
        snprintf(probe, sizeof probe, "%s%s%s", done, len && done[len - 1] != '/' ? "/" : "", comp);
        if (access(probe, F_OK) != 0 && strcmp(comp, ".") && strcmp(comp, "..")) {
            DIR *d = opendir(len ? done : ".");
            struct dirent *e;
            while (d && (e = readdir(d))) {
                if (!strcasecmp(e->d_name, comp)) { snprintf(comp, sizeof comp, "%s", e->d_name); break; }
            }
            if (d) closedir(d);
            snprintf(probe, sizeof probe, "%s%s%s", done, len && done[len - 1] != '/' ? "/" : "", comp);
        }
        snprintf(done, sizeof done, "%s", probe);
        len = strlen(done);
        p += k;
        while (*p == '/') p++;
    }
    snprintf(out, n, "%s", done);   /* a path that still does not exist stays as written, with the parts that matched fixed */
    return out;
}

FILE *plat_fopen(const char *path, const char *mode) {
    char p[4096];
    return fopen(plat_path(path, p, sizeof p), mode);
}

#define PATH(var, in) char var##_buf[4096]; const char *var = plat_path((in), var##_buf, sizeof var##_buf)

BOOL CreateDirectoryA(LPCSTR path, SECURITY_ATTRIBUTES *sa) { (void)sa; PATH(p, path); return mkdir(p, 0755) == 0; }
BOOL RemoveDirectoryA(LPCSTR path) { PATH(p, path); return rmdir(p) == 0; }
BOOL DeleteFileA(LPCSTR path)      { PATH(p, path); return unlink(p) == 0; }

BOOL MoveFileExA(LPCSTR from, LPCSTR to, DWORD flags) {
    PATH(a, from);
    PATH(b, to);
    if (!(flags & MOVEFILE_REPLACE_EXISTING) && access(b, F_OK) == 0) { errno = EEXIST; return FALSE; }
    return rename(a, b) == 0;
}

BOOL CopyFileA(LPCSTR from, LPCSTR to, BOOL fail_if_exists) {
    PATH(a, from);
    PATH(b, to);
    int in = open(a, O_RDONLY | O_CLOEXEC);
    if (in < 0) { plat_fail_errno(); return FALSE; }
    int out = open(b, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | (fail_if_exists ? O_EXCL : 0), 0644);
    if (out < 0) { plat_fail_errno(); close(in); return FALSE; }
    char buf[1 << 16];
    ssize_t n;
    int ok = 1;
    while (ok && (n = read(in, buf, sizeof buf)) != 0) {
        if (n < 0) { if (errno == EINTR) continue; ok = 0; break; }
        for (ssize_t done = 0; ok && done < n;) {
            ssize_t w = write(out, buf + done, (size_t)(n - done));
            if (w < 0 && errno != EINTR) ok = 0;
            else if (w > 0) done += w;
        }
    }
    if (!ok) plat_fail_errno();
    close(in);
    if (close(out)) ok = 0;
    if (!ok) unlink(b);                        /* no half copy left behind */
    return ok;
}

static void ft_from(FILETIME *ft, struct timespec ts) {
    uint64_t t = (uint64_t)ts.tv_sec * 10000000 + (uint64_t)ts.tv_nsec / 100 + 116444736000000000ull;
    ft->dwLowDateTime = (DWORD)t;
    ft->dwHighDateTime = (DWORD)(t >> 32);
}

BOOL GetFileAttributesExA(LPCSTR path, GET_FILEEX_INFO_LEVELS level, void *out) {
    (void)level;
    PATH(p, path);
    struct stat st;
    if (stat(p, &st)) return FALSE;
    WIN32_FILE_ATTRIBUTE_DATA *d = out;
    memset(d, 0, sizeof *d);
    d->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : 0x80 /* NORMAL */;
    ft_from(&d->ftLastWriteTime, st.st_mtim);
    ft_from(&d->ftLastAccessTime, st.st_atim);
    ft_from(&d->ftCreationTime, st.st_ctim);
    d->nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32);
    d->nFileSizeLow = (DWORD)st.st_size;
    return TRUE;
}

DWORD GetTempPathA(DWORD n, LPSTR out) {
    const char *t = getenv("TMPDIR");
    return (DWORD)snprintf(out, n, "%s/", t && *t ? t : "/tmp");
}

char *_fullpath(char *out, const char *path, size_t n) {
    PATH(p, path);
    if (p[0] == '/') {
        snprintf(out, n, "%s", p);
    } else {
        char cwd[4096];
        if (!getcwd(cwd, sizeof cwd)) return NULL;
        snprintf(out, n, "%s/%s", cwd, p);
    }
    return out;
}

HANDLE CreateFileA(LPCSTR path, DWORD acc, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD disposition, DWORD flags, HANDLE tmpl) {
    (void)share; (void)sa; (void)tmpl;
    PATH(p, path);
    int o = (acc & GENERIC_WRITE) ? ((acc & GENERIC_READ) ? O_RDWR : O_WRONLY) : O_RDONLY;
    switch (disposition) {
    case CREATE_NEW:        o |= O_CREAT | O_EXCL; break;
    case CREATE_ALWAYS:     o |= O_CREAT | O_TRUNC; break;
    case OPEN_ALWAYS:       o |= O_CREAT; break;
    case TRUNCATE_EXISTING: o |= O_TRUNC; break;
    default: break;                            /* OPEN_EXISTING */
    }
    if (flags & FILE_FLAG_WRITE_THROUGH) o |= O_DSYNC;
    int existed = disposition == CREATE_ALWAYS || disposition == OPEN_ALWAYS ? access(p, F_OK) == 0 : 0;
    int fd = open(p, o | O_CLOEXEC, 0644);
    if (fd < 0) { plat_fail_errno(); return INVALID_HANDLE_VALUE; }
    struct stat st;
    if (!fstat(fd, &st) && S_ISDIR(st.st_mode)) { close(fd); errno = EISDIR; plat_fail_errno(); return INVALID_HANDLE_VALUE; }
    PH *h = plat_ph_new(H_FILE, 1);
    if (!h) { close(fd); return INVALID_HANDLE_VALUE; }
    h->fd = fd;
    if (existed) plat_set_last_error(ERROR_ALREADY_EXISTS);
    else plat_ok_error();
    return h;
}

HANDLE CreateFileW(LPCWSTR path, DWORD access, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD disposition, DWORD flags, HANDLE tmpl) {
    char p[4096];
    if (!WideCharToMultiByte(CP_UTF8, 0, path, -1, p, sizeof p, NULL, NULL)) return INVALID_HANDLE_VALUE;
    return CreateFileA(p, access, share, sa, disposition, flags, tmpl);
}

int _get_osfhandle_fd(HANDLE h) { return plat_file_fd(h); }

BOOL ReadFile(HANDLE h, LPVOID buf, DWORD n, DWORD *got, OVERLAPPED *ov) {
    int fd = plat_file_fd(h);
    if (got) *got = 0;
    size_t done = 0;
    off_t off = ov ? (off_t)(((uint64_t)ov->OffsetHigh << 32) | ov->Offset) : 0;
#ifdef __APPLE__
    plat_ww_touch((uintptr_t)buf, n);
#endif
    while (done < n) {
        ssize_t r = ov ? pread(fd, (uint8_t *)buf + done, n - done, off + (off_t)done)
                       : read(fd, (uint8_t *)buf + done, n - done);
        if (r < 0) {
            if (errno == EINTR) continue;
            plat_fail_errno();
            if (got) *got = (DWORD)done;
            return FALSE;
        }
        if (r == 0) break;
        done += (size_t)r;
    }
    if (got) *got = (DWORD)done;
    if (ov) ov->InternalHigh = done;
    return TRUE;
}

BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD n, DWORD *put, OVERLAPPED *ov) {
    int fd = plat_file_fd(h);
    if (put) *put = 0;
    size_t done = 0;
    off_t off = ov ? (off_t)(((uint64_t)ov->OffsetHigh << 32) | ov->Offset) : 0;
    while (done < n) {
        ssize_t r = ov ? pwrite(fd, (const uint8_t *)buf + done, n - done, off + (off_t)done)
                       : write(fd, (const uint8_t *)buf + done, n - done);
        if (r < 0) {
            if (errno == EINTR) continue;
            plat_fail_errno();
            if (put) *put = (DWORD)done;
            return FALSE;
        }
        done += (size_t)r;
    }
    if (put) *put = (DWORD)done;
    return TRUE;
}

BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER to, LARGE_INTEGER *pos, DWORD how) {
    off_t r = lseek(plat_file_fd(h), (off_t)to.QuadPart, how == FILE_END ? SEEK_END : how == FILE_CURRENT ? SEEK_CUR : SEEK_SET);
    if (r < 0) { plat_fail_errno(); return FALSE; }
    if (pos) pos->QuadPart = r;
    return TRUE;
}

BOOL SetEndOfFile(HANDLE h) {
    int fd = plat_file_fd(h);
    off_t at = lseek(fd, 0, SEEK_CUR);
    if (at < 0 || ftruncate(fd, at)) { plat_fail_errno(); return FALSE; }
    return TRUE;
}

BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER *size) {
    struct stat st;
    if (fstat(plat_file_fd(h), &st)) { plat_fail_errno(); return FALSE; }
    size->QuadPart = st.st_size;
    return TRUE;
}

BOOL FlushFileBuffers(HANDLE h) { return fsync(plat_file_fd(h)) == 0; }

DWORD GetFileAttributesA(LPCSTR path) {
    PATH(p, path);
    struct stat st;
    if (stat(p, &st)) { plat_fail_errno(); return INVALID_FILE_ATTRIBUTES; }
    return S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : (st.st_mode & S_IWUSR) ? FILE_ATTRIBUTE_NORMAL : FILE_ATTRIBUTE_READONLY;
}

BOOL SetFileAttributesA(LPCSTR path, DWORD attr) {
    PATH(p, path);
    struct stat st;
    if (stat(p, &st)) { plat_fail_errno(); return FALSE; }
    mode_t m = (attr & FILE_ATTRIBUTE_READONLY) ? st.st_mode & ~(mode_t)0222 : st.st_mode | S_IWUSR;
    return chmod(p, m) == 0;
}

static int find_next(PH *h, WIN32_FIND_DATAA *fd) {
    struct dirent *e;
    while ((e = readdir(h->dir))) {
        if (fnmatch(h->pattern, e->d_name, FNM_CASEFOLD)) continue;
        char full[4096];
        snprintf(full, sizeof full, "%s/%s", h->dir_path, e->d_name);
        struct stat st;
        if (stat(full, &st)) continue;
        memset(fd, 0, sizeof *fd);
        fd->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
        ft_from(&fd->ftLastWriteTime, st.st_mtim);
        ft_from(&fd->ftLastAccessTime, st.st_atim);
        ft_from(&fd->ftCreationTime, st.st_ctim);
        fd->nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32);
        fd->nFileSizeLow = (DWORD)st.st_size;
        snprintf(fd->cFileName, sizeof fd->cFileName, "%s", e->d_name);
        return 1;
    }
    errno = 0;
    plat_set_last_error(ERROR_NO_MORE_FILES);
    return 0;
}

HANDLE FindFirstFileA(LPCSTR pattern, WIN32_FIND_DATAA *fd) {
    PATH(p, pattern);
    const char *slash = strrchr(p, '/');
    char dir[4096];
    snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash - p) : 1, slash ? p : ".");
    if (!dir[0]) snprintf(dir, sizeof dir, "/");
    PH *h = plat_ph_new(H_FIND, 1);
    if (!h) return INVALID_HANDLE_VALUE;
    h->dir = opendir(dir);
    if (!h->dir) { plat_fail_errno(); plat_ph_release(h); return INVALID_HANDLE_VALUE; }
    h->dir_path = strdup(dir);
    h->pattern = strdup(slash ? slash + 1 : p);
    if (!strcmp(h->pattern, "*.*")) h->pattern[1] = 0;
    if (!find_next(h, fd)) { FindClose(h); plat_set_last_error(ERROR_FILE_NOT_FOUND); return INVALID_HANDLE_VALUE; }
    return h;
}

BOOL FindNextFileA(HANDLE h, WIN32_FIND_DATAA *fd) { return find_next(h, fd); }

static void find_w(const WIN32_FIND_DATAA *a, WIN32_FIND_DATAW *w) {
    memset(w, 0, sizeof *w);
    w->dwFileAttributes = a->dwFileAttributes;
    w->ftCreationTime = a->ftCreationTime;
    w->ftLastAccessTime = a->ftLastAccessTime;
    w->ftLastWriteTime = a->ftLastWriteTime;
    w->nFileSizeHigh = a->nFileSizeHigh;
    w->nFileSizeLow = a->nFileSizeLow;
    MultiByteToWideChar(CP_UTF8, 0, a->cFileName, -1, w->cFileName, MAX_PATH);
}

HANDLE FindFirstFileW(LPCWSTR pattern, WIN32_FIND_DATAW *fd) {
    char p[4096];
    WIN32_FIND_DATAA a;
    if (!WideCharToMultiByte(CP_UTF8, 0, pattern, -1, p, sizeof p, NULL, NULL)) return INVALID_HANDLE_VALUE;
    HANDLE h = FindFirstFileA(p, &a);
    if (h != INVALID_HANDLE_VALUE) find_w(&a, fd);
    return h;
}

BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW *fd) {
    WIN32_FIND_DATAA a;
    if (!find_next(h, &a)) return FALSE;
    find_w(&a, fd);
    return TRUE;
}

BOOL FindClose(HANDLE h) {
    PH *p = h;
    if (!p || h == INVALID_HANDLE_VALUE || p->kind != H_FIND) return FALSE;
    closedir(p->dir);
    free(p->dir_path);
    free(p->pattern);
    plat_ph_release(p);
    return TRUE;
}

int MultiByteToWideChar(UINT cp, DWORD flags, LPCSTR in, int n, WCHAR *out, int cap) {
    (void)cp; (void)flags;
    size_t len = n < 0 ? strlen(in) + 1 : (size_t)n;
    mbstate_t st;
    memset(&st, 0, sizeof st);
    int count = 0;
    for (size_t i = 0; i < len;) {
        wchar_t wc;
        size_t k = in[i] ? mbrtowc(&wc, in + i, len - i, &st) : (wc = 0, 1);
        if (k == (size_t)-1 || k == (size_t)-2) { wc = 0xFFFD; k = 1; memset(&st, 0, sizeof st); }
        if (cap) { if (count >= cap) return 0; out[count] = wc; }
        count++;
        i += k;
    }
    return count;
}

int WideCharToMultiByte(UINT cp, DWORD flags, LPCWSTR in, int n, LPSTR out, int cap, LPCSTR dflt, BOOL *used) {
    (void)cp; (void)flags; (void)dflt;
    if (used) *used = FALSE;
    size_t len = n < 0 ? wcslen(in) + 1 : (size_t)n;
    mbstate_t st;
    memset(&st, 0, sizeof st);
    int count = 0;
    for (size_t i = 0; i < len; i++) {
        char buf[8];
        size_t k = in[i] ? wcrtomb(buf, in[i], &st) : (buf[0] = 0, 1);
        if (k == (size_t)-1) { buf[0] = '?'; k = 1; if (used) *used = TRUE; }
        if (cap) { if (count + (int)k > cap) return 0; memcpy(out + count, buf, k); }
        count += (int)k;
    }
    return count;
}

__attribute__((constructor)) static void utf8_locale(void) {
    if (!setlocale(LC_CTYPE, "C.UTF-8") && !setlocale(LC_CTYPE, "en_US.UTF-8")) setlocale(LC_CTYPE, "");
}

HANDLE CreateFileMappingA(HANDLE file, SECURITY_ATTRIBUTES *sa, DWORD prot, DWORD hi, DWORD lo, LPCSTR name) {
    (void)sa; (void)prot; (void)hi; (void)lo; (void)name;
    int fd = dup(plat_file_fd(file));
    if (fd < 0) { plat_fail_errno(); return NULL; }
    PH *h = plat_ph_new(H_MAP, 1);
    if (!h) { close(fd); return NULL; }
    h->fd = fd;
    return h;
}

typedef struct { void *base; size_t len; } View;
static View g_views[256];
static pthread_mutex_t g_view_lock = PTHREAD_MUTEX_INITIALIZER;

LPVOID MapViewOfFile(HANDLE map, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T n) {
    (void)access;
    uint64_t off = ((uint64_t)off_hi << 32) | off_lo, at = off & ~(uint64_t)4095;
    if (!n) { struct stat st; if (fstat(plat_file_fd(map), &st)) return NULL; n = (SIZE_T)((uint64_t)st.st_size - off); }
    size_t len = (size_t)(off - at) + n;
    uint8_t *p = mmap(NULL, len, PROT_READ, MAP_SHARED, plat_file_fd(map), (off_t)at);
    if (p == MAP_FAILED) { plat_fail_errno(); return NULL; }
    pthread_mutex_lock(&g_view_lock);
    for (int i = 0; i < 256; i++) if (!g_views[i].base) { g_views[i] = (View){ p, len }; break; }
    pthread_mutex_unlock(&g_view_lock);
    return p + (off - at);
}

BOOL UnmapViewOfFile(LPCVOID v) {
    uintptr_t a = (uintptr_t)v & ~(uintptr_t)4095;
    pthread_mutex_lock(&g_view_lock);
    for (int i = 0; i < 256; i++) {
        if (g_views[i].base && (uintptr_t)g_views[i].base <= a && a < (uintptr_t)g_views[i].base + g_views[i].len) {
            View w = g_views[i];
            g_views[i].base = NULL;
            pthread_mutex_unlock(&g_view_lock);
            return munmap(w.base, w.len) == 0;
        }
    }
    pthread_mutex_unlock(&g_view_lock);
    return FALSE;
}
#endif
