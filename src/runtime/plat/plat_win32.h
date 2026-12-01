/* Host platform layer, Windows: <windows.h> plus thin wrappers that make exactly the calls the runtime made before,
 * so the Windows build does not change. Included only through plat.h (which defines PLAT_NONE/RO/RW). */
#ifndef RECOMP_PLAT_WIN32_H
#define RECOMP_PLAT_WIN32_H

#include <windows.h>

/* rw memory at exactly addr (NULL when it cannot be mapped there) */
static inline void *plat_map_fixed(uint64_t addr, size_t size) {
    void *p = VirtualAlloc((void *)(uintptr_t)addr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    return p == (void *)(uintptr_t)addr ? p : NULL;
}
static inline void *plat_alloc(size_t size) { return VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); }
/* frees a plat_alloc/plat_reserve block; size is ignored here (MEM_RELEASE takes the whole reservation) */
static inline int plat_free(void *p, size_t size) { (void)size; return p && VirtualFree(p, 0, MEM_RELEASE) != 0; }
static inline void *plat_reserve(size_t size) { return VirtualAlloc(NULL, size, MEM_RESERVE, PAGE_NOACCESS); }
static inline int plat_commit(void *p, size_t size) { return VirtualAlloc(p, size, MEM_COMMIT, PAGE_READWRITE) == p; }
static inline int plat_protect(void *p, size_t size, int prot) {
    DWORD old;
    return VirtualProtect(p, size, prot == PLAT_RW ? PAGE_READWRITE : prot == PLAT_RO ? PAGE_READONLY : PAGE_NOACCESS, &old) != 0;
}

#endif
