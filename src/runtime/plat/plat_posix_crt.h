/* Host platform layer, POSIX: the MSVC C runtime names the runtime calls (case-insensitive compares, 64-bit seeks,
 * _putenv, _aligned_*). Included only through plat.h. */
#ifndef RECOMP_PLAT_POSIX_CRT_H
#define RECOMP_PLAT_POSIX_CRT_H

#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define _strdup strdup
#define _fseeki64 fseeko
#define _ftelli64 ftello
#define _putenv(s) putenv(strdup(s))
#define _putenv_s(k, v) setenv((k), (v), 1)
static inline char *_strlwr(char *s) { for (char *p = s; *p; p++) *p = (char)tolower((unsigned char)*p); return s; }

/* _aligned_*: glibc's free and malloc_usable_size accept memory from aligned_alloc / posix_memalign */
static inline void *_aligned_malloc(size_t n, size_t align) { void *p; return posix_memalign(&p, align, n) ? NULL : p; }
static inline void _aligned_free(void *p) { free(p); }
static inline size_t _aligned_msize(void *p, size_t align, size_t off) { (void)align; (void)off; return malloc_usable_size(p); }
static inline void *_aligned_realloc(void *p, size_t n, size_t align) {
    if (!p) return _aligned_malloc(n, align);
    void *q = _aligned_malloc(n, align);
    if (!q) return NULL;   /* like realloc: the old block stays valid */
    size_t old = malloc_usable_size(p);
    memcpy(q, p, old < n ? old : n);
    free(p);
    return q;
}

#endif
