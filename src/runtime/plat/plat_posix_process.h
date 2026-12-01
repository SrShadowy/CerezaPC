/* Host platform layer, POSIX: modules, process exit, and the diagnostics the runtime uses on Windows only (profilers,
 * watchdogs, crash walks): here they fail the way Windows calls are allowed to, and the code that uses them already
 * reports nothing then. Included only through plat.h. */
#ifndef RECOMP_PLAT_POSIX_PROCESS_H
#define RECOMP_PLAT_POSIX_PROCESS_H

/* modules and process */
HMODULE LoadLibraryA(LPCSTR name);
#define LoadLibraryExA(name, file, flags) LoadLibraryA(name)
#define LOAD_WITH_ALTERED_SEARCH_PATH 8u
void *GetProcAddress(HMODULE m, LPCSTR name);
HMODULE GetModuleHandleA(LPCSTR name);
DWORD GetModuleFileNameA(HMODULE m, LPSTR out, DWORD n);
#define GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT 2u
#define GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS 4u
BOOL GetModuleHandleExA(DWORD flags, LPCSTR name_or_addr, HMODULE *out);
DWORD GetLastError(void);
void RaiseException(DWORD code, DWORD flags, DWORD n, const ULONG_PTR *args);
BOOL GetUserNameW(WCHAR *out, DWORD *n);
extern int __argc;
extern char **__argv;
__attribute__((noreturn)) void plat_exit_process(int code);
#define ExitProcess(code) plat_exit_process((int)(code))

/* diagnostics: thread contexts, unwinding and exception handlers */
typedef struct { DWORD ContextFlags; DWORD64 Dr0, Dr1, Dr2, Dr3, Dr6, Dr7, Rax, Rcx, Rdx, Rbx, Rsp, Rbp, Rsi, Rdi, Rip; } CONTEXT;
#define CONTEXT_CONTROL 1u
#define CONTEXT_INTEGER 2u
#define CONTEXT_FULL 7u
#define CONTEXT_DEBUG_REGISTERS 0x10u
typedef struct { DWORD BeginAddress, EndAddress, UnwindData; } RUNTIME_FUNCTION;
#define UNW_FLAG_NHANDLER 0u
typedef struct { DWORD ExceptionCode, ExceptionFlags; void *ExceptionRecord; PVOID ExceptionAddress; DWORD NumberParameters; ULONG_PTR ExceptionInformation[15]; } EXCEPTION_RECORD;
typedef struct { EXCEPTION_RECORD *ExceptionRecord; CONTEXT *ContextRecord; } EXCEPTION_POINTERS;
#define EXCEPTION_ACCESS_VIOLATION 0xC0000005u
#define EXCEPTION_SINGLE_STEP 0x80000004u
#define EXCEPTION_EXECUTE_HANDLER 1
#define EXCEPTION_CONTINUE_SEARCH 0
#define EXCEPTION_CONTINUE_EXECUTION (-1)
#define GetThreadContext(h, c) FALSE
#define SetThreadContext(h, c) FALSE
#define RtlCaptureContext(c) memset((c), 0, sizeof *(c))
#define RtlLookupFunctionEntry(pc, base, t) ((RUNTIME_FUNCTION *)NULL)
#define RtlVirtualUnwind(...) ((void *)NULL)
#define AddVectoredExceptionHandler(first, fn) ((PVOID)NULL)
#define RemoveVectoredExceptionHandler(h) 0
#define SetUnhandledExceptionFilter(fn) ((void *)NULL)
#define NTAPI

/* diagnostics: other threads and processes, snapshots, counters */
#define THREAD_GET_CONTEXT 8u
#define THREAD_SET_CONTEXT 0x10u
#define THREAD_SUSPEND_RESUME 2u
#define THREAD_QUERY_INFORMATION 0x40u
#define OpenThread(access, inherit, id) ((HANDLE)NULL)
typedef struct { DWORD dwSize, cntUsage, th32ThreadID, th32OwnerProcessID; LONG tpBasePri, tpDeltaPri; DWORD dwFlags; } THREADENTRY32;
typedef struct { DWORD dwSize, th32ModuleID, th32ProcessID, GlblcntUsage, ProccntUsage; BYTE *modBaseAddr; DWORD modBaseSize; HMODULE hModule;
                 char szModule[256], szExePath[MAX_PATH]; } MODULEENTRY32;
#define TH32CS_SNAPTHREAD 4u
#define TH32CS_SNAPMODULE 8u
#define CreateToolhelp32Snapshot(flags, pid) INVALID_HANDLE_VALUE
#define Thread32First(h, te) FALSE
#define Thread32Next(h, te) FALSE
#define Module32First(h, me) FALSE
#define Module32Next(h, me) FALSE
#define ReadProcessMemory(p, a, b, n, got) FALSE
#define GetCurrentProcess() ((HANDLE)(intptr_t)-1)
#define OpenProcess(access, inherit, pid) ((HANDLE)NULL)
#define DUPLICATE_SAME_ACCESS 2u
#define DuplicateHandle(...) FALSE
typedef struct { DWORD cb, PageFaultCount; SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage,
                 QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage; } PROCESS_MEMORY_COUNTERS;
#define GetProcessMemoryInfo(p, pmc, cb) (memset((pmc), 0, (cb)), FALSE)
#define GetThreadTimes(...) FALSE
#define GetProcessTimes(...) FALSE
#define GetSystemTimes(...) FALSE
#define QueryThreadCycleTime(h, c) (*(c) = 0, FALSE)
BOOL GetProcessAffinityMask(HANDLE p, DWORD_PTR *proc, DWORD_PTR *sys);
BOOLEAN SystemFunction036(PVOID buf, ULONG n);   /* RtlGenRandom */

/* the OpenGL back end (WGL) is Windows only; Linux renders with Vulkan */
#define wglGetProcAddress(name) ((void *)NULL)

#endif
