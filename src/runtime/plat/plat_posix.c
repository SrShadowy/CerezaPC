/* Linux and macOS builds: core handle pool, errors, modules, time, system info, RNG and CryptoAPI.
 * Synchronization/fibers live in plat_posix_sync.c, memory/write-watch in plat_posix_mem.c (+ _linux.c / _apple.c), and files/maps in plat_posix_fs.c. */
#ifndef _WIN32
#include "plat_posix_internal.h"
#include "plat_hash.h"                        /* SHA-1 / MD5 of our own: no libcrypto */
#include <dlfcn.h>
#ifndef __APPLE__
#include <sys/random.h>
#endif

static __thread DWORD t_last_error;

int64_t plat_mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

struct timespec plat_ns_to_ts(int64_t ns) {
    struct timespec ts = { ns / 1000000000, ns % 1000000000 };
    return ts;
}

struct timespec plat_realtime_after(DWORD ms) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    int64_t ns = (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec + (int64_t)ms * 1000000;
    return plat_ns_to_ts(ns);
}

DWORD plat_self_tid(void) {
#ifdef __APPLE__
    uint64_t id = 0;
    pthread_threadid_np(NULL, &id);
    return (DWORD)id;
#else
    return (DWORD)syscall(SYS_gettid);
#endif
}

PH *plat_ph_new(int kind, int refs) {
    PH *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    h->kind = kind;
    h->refs = refs;
    pthread_mutex_init(&h->m, NULL);
#ifdef __APPLE__
    pthread_cond_init(&h->cv, NULL);
#else
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&h->cv, &ca);
    pthread_condattr_destroy(&ca);
#endif
    return h;
}

void plat_ph_wait_until(PH *h, int64_t until) {
#ifdef __APPLE__
    int64_t left = until - plat_mono_ns();
    struct timespec ts = plat_ns_to_ts(left > 0 ? left : 0);
    pthread_cond_timedwait_relative_np(&h->cv, &h->m, &ts);
#else
    struct timespec ts = plat_ns_to_ts(until);
    pthread_cond_timedwait(&h->cv, &h->m, &ts);
#endif
}

void plat_ph_release(PH *h) {
    if (__atomic_sub_fetch(&h->refs, 1, __ATOMIC_ACQ_REL)) return;
    pthread_mutex_destroy(&h->m);
    pthread_cond_destroy(&h->cv);
    free(h);
}

int plat_file_fd(HANDLE h) {
    PH *p = h;
    return h && h != INVALID_HANDLE_VALUE && (p->kind == H_FILE || p->kind == H_MAP) ? p->fd : -1;
}

BOOL CloseHandle(HANDLE h) {
    if (!h || h == INVALID_HANDLE_VALUE || h == PSEUDO_THREAD) return FALSE;
    PH *p = h;
    if (p->kind == H_FILE || p->kind == H_MAP) close(p->fd);
    plat_ph_release(h);
    return TRUE;
}

HANDLE plat_fd_handle(int fd) {
    static __thread PH h;                      /* never released: kind H_FILE without an owner */
    h.kind = H_FILE;
    h.refs = 1 << 30;
    h.fd = fd;
    return &h;
}

DWORD plat_err_from_errno(int e) {
    switch (e) {
    case ENOENT: return ERROR_FILE_NOT_FOUND;
    case ENOTDIR: return ERROR_PATH_NOT_FOUND;
    case EACCES:
    case EPERM: return ERROR_ACCESS_DENIED;
    case EEXIST: return ERROR_ALREADY_EXISTS;
    default: return (DWORD)e;
    }
}

#undef GetLastError
DWORD GetLastError(void) { return t_last_error ? t_last_error : plat_err_from_errno(errno); }
void plat_fail_errno(void) { t_last_error = plat_err_from_errno(errno); }
void plat_ok_error(void) { t_last_error = 0; errno = 0; }
void plat_set_last_error(DWORD err) { t_last_error = err; }

void GetSystemInfo(SYSTEM_INFO *si) {
    memset(si, 0, sizeof *si);
    si->wProcessorArchitecture = 9;            /* PROCESSOR_ARCHITECTURE_AMD64 */
    si->dwPageSize = 4096;
    si->dwAllocationGranularity = 65536;
    si->lpMinimumApplicationAddress = (void *)0x10000;
    si->lpMaximumApplicationAddress = (void *)0x7ffffffeffffull;
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    si->dwNumberOfProcessors = n > 0 ? (DWORD)n : 1;
    si->dwActiveProcessorMask = si->dwNumberOfProcessors >= 64 ? ~(DWORD_PTR)0 : ((DWORD_PTR)1 << si->dwNumberOfProcessors) - 1;
}

BOOL GetProcessAffinityMask(HANDLE p, DWORD_PTR *proc, DWORD_PTR *sys) {
    (void)p;
#ifdef __APPLE__
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    *proc = *sys = n >= 64 ? ~(DWORD_PTR)0 : ((DWORD_PTR)1 << (n > 0 ? n : 1)) - 1;
    return TRUE;
#else
    cpu_set_t set;
    *proc = *sys = 0;
    if (sched_getaffinity(0, sizeof set, &set)) return FALSE;
    for (int i = 0; i < 64; i++) if (CPU_ISSET(i, &set)) *proc |= (DWORD_PTR)1 << i;
    *sys = *proc;
    return TRUE;
#endif
}

HMODULE LoadLibraryA(LPCSTR name) {
    static const char *const map[][2] = {
#ifdef __APPLE__
        {"vulkan-1.dll", "libvulkan.1.dylib"}, {"wt_glslang.dll", "libwt_glslang.dylib"},
        {"SDL3.dll", "libSDL3.0.dylib"}, {"libopus-0.dll", "libopus.0.dylib"},
#else
        {"vulkan-1.dll", "libvulkan.so.1"}, {"wt_glslang.dll", "libwt_glslang.so"},
        {"SDL3.dll", "libSDL3.so.0"}, {"libopus-0.dll", "libopus.so.0"},
#endif
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
        if (strcasecmp(name, map[i][0])) continue;
        void *h = dlopen(map[i][1], RTLD_NOW);
#ifdef __APPLE__
        {
            const char *brew = getenv("HOMEBREW_PREFIX");
            const char *const dirs[] = { brew && *brew ? brew : "/opt/homebrew", "/usr/local" };
            for (size_t d = 0; !h && d < sizeof dirs / sizeof dirs[0]; d++) {
                char path[MAX_PATH + 64];
                snprintf(path, sizeof path, "%s/lib/%s", dirs[d], map[i][1]);
                h = dlopen(path, RTLD_NOW);
            }
        }
#endif
        if (!h && strchr(map[i][1], '/') == NULL) {
            char path[MAX_PATH + 64];
            DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
            char *slash = n ? strrchr(path, '/') : NULL;
            if (slash) {
                snprintf(slash + 1, sizeof path - (size_t)(slash + 1 - path), "%s", map[i][1]);
                h = dlopen(path, RTLD_NOW);
            }
        }
        return h;
    }
    size_t n = strlen(name);
    if (n > 4 && !strcasecmp(name + n - 4, ".dll")) return NULL;
    return dlopen(name, RTLD_NOW);
}

void *GetProcAddress(HMODULE m, LPCSTR name) { return dlsym(!m || m == SELF_MODULE ? RTLD_DEFAULT : m, name); }
HMODULE GetModuleHandleA(LPCSTR name) { return name ? NULL : SELF_MODULE; }

DWORD GetModuleFileNameA(HMODULE m, LPSTR out, DWORD n) {
    (void)m;
#ifdef __APPLE__
    char raw[4096], real[4096];
    uint32_t cap = sizeof raw;
    if (!n || _NSGetExecutablePath(raw, &cap) || !realpath(raw, real) || strlen(real) >= n) {
        if (n) out[0] = 0;
        return 0;
    }
    strcpy(out, real);
    return (DWORD)strlen(out);
#else
    ssize_t len = readlink("/proc/self/exe", out, n ? n - 1 : 0);
    if (len < 0) { if (n) out[0] = 0; return 0; }
    out[len] = 0;
    return (DWORD)len;
#endif
}

BOOL GetModuleHandleExA(DWORD flags, LPCSTR name_or_addr, HMODULE *out) {
    *out = NULL;
    if (!(flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS)) {
        *out = GetModuleHandleA(name_or_addr);
        return *out != NULL;
    }
    Dl_info di;
    if (!dladdr(name_or_addr, &di) || !di.dli_fname) return FALSE;
    void *h = dlopen(di.dli_fname, RTLD_NOW | RTLD_NOLOAD);
    if (h) dlclose(h);
    *out = h;
    return h != NULL;
}

void (*plat_exit_hook)(int code);
void plat_exit_process(int code) {
    fflush(NULL);
    if (plat_exit_hook) plat_exit_hook(code);
    _exit(code);
}

void RaiseException(DWORD code, DWORD flags, DWORD n, const ULONG_PTR *args) {
    (void)code; (void)flags; (void)n; (void)args;
}

BOOLEAN SystemFunction036(PVOID buf, ULONG n) {
#ifdef __APPLE__
    arc4random_buf(buf, n);
    return TRUE;
#else
    for (ULONG done = 0; done < n;) {
        ssize_t r = getrandom((uint8_t *)buf + done, n - done, 0);
        if (r < 0) { if (errno == EINTR) continue; return FALSE; }
        done += (ULONG)r;
    }
    return TRUE;
#endif
}

BOOL GetUserNameW(WCHAR *out, DWORD *n) {
    const char *u = getenv("USER");
    if (!u || !*u) u = getlogin();
    if (!u || !*u) return FALSE;
    int k = MultiByteToWideChar(CP_UTF8, 0, u, -1, out, (int)*n);
    if (!k) return FALSE;
    *n = (DWORD)k;
    return TRUE;
}

int __argc;
char **__argv;
__attribute__((constructor)) static void save_args(int argc, char **argv) { __argc = argc; __argv = argv; }

BOOL CryptAcquireContextA(HCRYPTPROV *p, LPCSTR c, LPCSTR prov, DWORD type, DWORD flags) { (void)c; (void)prov; (void)type; (void)flags; *p = 1; return TRUE; }
BOOL CryptReleaseContext(HCRYPTPROV p, DWORD flags) { (void)p; (void)flags; return TRUE; }
BOOL CryptGenRandom(HCRYPTPROV p, DWORD n, BYTE *out) { (void)p; return SystemFunction036(out, n); }

BOOL CryptCreateHash(HCRYPTPROV p, UINT alg, HCRYPTPROV key, DWORD flags, HCRYPTHASH *h) {
    (void)p; (void)key; (void)flags;
    PlatHash *ph = alg == CALG_SHA1 || alg == CALG_MD5 ? malloc(sizeof *ph) : NULL;
    if (!ph) { *h = 0; return FALSE; }
    ph_init(ph, alg == CALG_SHA1);
    *h = (HCRYPTHASH)ph;
    return TRUE;
}

BOOL CryptHashData(HCRYPTHASH h, const BYTE *data, DWORD n, DWORD flags) { (void)flags; ph_update((PlatHash *)h, data, n); return TRUE; }

BOOL CryptGetHashParam(HCRYPTHASH h, DWORD param, BYTE *out, DWORD *n, DWORD flags) {
    (void)flags;
    PlatHash *ph = (PlatHash *)h;
    unsigned size = ph->sha1 ? 20 : 16;
    if (param != HP_HASHVAL || *n < size) { *n = size; return FALSE; }
    *n = ph_final(ph, out);
    return TRUE;
}

BOOL CryptDestroyHash(HCRYPTHASH h) { free((PlatHash *)h); return TRUE; }
#endif
