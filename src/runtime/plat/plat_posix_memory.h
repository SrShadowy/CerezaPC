/* Host platform layer, POSIX: VirtualAlloc and friends over mmap (plat_posix_mem.c), and the plat_* guest-memory
 * calls, whose reserve/commit model differs from Windows. Included only through plat.h. */
#ifndef RECOMP_PLAT_POSIX_MEMORY_H
#define RECOMP_PLAT_POSIX_MEMORY_H

/* memory: VirtualAlloc and friends over mmap (plat_posix_mem.c); MEM_WRITE_WATCH with GetWriteWatch on userfaultfd (Linux)
 * or write faults (macOS): plat_posix_mem_linux.c / plat_posix_mem_apple.c */
#define MEM_COMMIT 0x1000u
#define MEM_RESERVE 0x2000u
#define MEM_DECOMMIT 0x4000u
#define MEM_RELEASE 0x8000u
#define MEM_FREE 0x10000u
#define MEM_WRITE_WATCH 0x200000u
#define PAGE_NOACCESS 0x01u
#define PAGE_READONLY 0x02u
#define PAGE_READWRITE 0x04u
#define PAGE_EXECUTE_READ 0x20u
#define PAGE_EXECUTE_READWRITE 0x40u
#define PAGE_GUARD 0x100u
#define WRITE_WATCH_FLAG_RESET 1u
typedef struct { PVOID BaseAddress, AllocationBase; DWORD AllocationProtect; SIZE_T RegionSize; DWORD State, Protect, Type; } MEMORY_BASIC_INFORMATION;
typedef struct { WORD wProcessorArchitecture, wReserved; DWORD dwPageSize; LPVOID lpMinimumApplicationAddress, lpMaximumApplicationAddress;
                 DWORD_PTR dwActiveProcessorMask; DWORD dwNumberOfProcessors, dwProcessorType, dwAllocationGranularity; WORD wProcessorLevel, wProcessorRevision; } SYSTEM_INFO;
LPVOID VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD prot);
BOOL VirtualFree(LPVOID addr, SIZE_T size, DWORD type);
BOOL VirtualProtect(LPVOID addr, SIZE_T size, DWORD prot, DWORD *old);
SIZE_T VirtualQuery(LPCVOID addr, MEMORY_BASIC_INFORMATION *mi, SIZE_T len);
BOOL IsBadReadPtr(const void *p, UINT_PTR n);
#define IsBadWritePtr(p, n) IsBadReadPtr((p), (n))
UINT GetWriteWatch(DWORD flags, PVOID base, SIZE_T size, PVOID *addrs, ULONG_PTR *count, ULONG *gran);
UINT ResetWriteWatch(LPVOID base, SIZE_T size);
void GetSystemInfo(SYSTEM_INFO *si);

#ifdef __APPLE__
/* macOS: no MAP_FIXED_NOREPLACE (mmap takes an address as a hint it need not follow): plat_map_at (plat_posix_mem_apple.c) asks
 * Mach for exactly that address, which fails when something is there. No MAP_NORESERVE or MAP_STACK either (memory is
 * not accounted before it is touched anyway). The host's pages are 16 KB where the guest's are 4 KB: plat_mprotect
 * changes the host pages a 4 KB range can be given. */
#define MAP_NORESERVE 0
#define MAP_STACK 0
int plat_mprotect(void *p, size_t size, int prot);
void *plat_map_at(uint64_t addr, size_t size, int prot);   /* NULL when it cannot be mapped there */
static inline void *plat_map_fixed(uint64_t addr, size_t size) { return plat_map_at(addr, size, PROT_READ | PROT_WRITE); }
#else
#define plat_mprotect mprotect
static inline void *plat_map_fixed(uint64_t addr, size_t size) {
    void *p = mmap((void *)(uintptr_t)addr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    return p == (void *)(uintptr_t)addr ? p : NULL;   /* kernels before 4.17 ignore the flag and may map elsewhere */
}
#endif
static inline void *plat_alloc(size_t size) {
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}
/* plat_alloc/plat_reserve are raw mmaps, not in VirtualAlloc's region table: VirtualFree cannot free them here */
static inline int plat_free(void *p, size_t size) { return p && munmap(p, size) == 0; }
static inline void *plat_reserve(size_t size) {
    void *p = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}
static inline int plat_commit(void *p, size_t size) { return plat_mprotect(p, size, PROT_READ | PROT_WRITE) == 0; }
static inline int plat_protect(void *p, size_t size, int prot) {
    return plat_mprotect(p, size, prot == PLAT_RW ? PROT_READ | PROT_WRITE : prot == PLAT_RO ? PROT_READ : PROT_NONE) == 0;
}

#endif
