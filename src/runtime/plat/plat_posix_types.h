/* Host platform layer, POSIX (Linux, macOS): the system headers and the Win32 base types and constants the runtime
 * uses everywhere. Included only through plat.h. */
#ifndef RECOMP_PLAT_POSIX_TYPES_H
#define RECOMP_PLAT_POSIX_TYPES_H

#include <errno.h>
#include <malloc.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <ctype.h>
#include <strings.h>
#include <wchar.h>

typedef int32_t LONG, BOOL, INT;
typedef int64_t LONG64, LONGLONG, INT64, INT_PTR, LONG_PTR;
typedef uint64_t ULONG64;
typedef uint32_t DWORD, UINT, ULONG, UINT32;
typedef uint64_t DWORD64, ULONGLONG, UINT64, ULONG_PTR, DWORD_PTR, UINT_PTR;
typedef uint16_t WORD;
typedef wchar_t WCHAR;          /* 32-bit here: the runtime writes its wide strings as L"..." literals */
typedef int16_t SHORT;
typedef uint16_t USHORT;
typedef uint8_t BYTE, BOOLEAN;
typedef size_t SIZE_T;
typedef void *HANDLE, *HMODULE, *HINSTANCE, *LPVOID, *PVOID;
typedef const void *LPCVOID;
typedef char *LPSTR;
typedef const char *LPCSTR;
typedef const WCHAR *LPCWSTR;
typedef int32_t HRESULT;
typedef union { int64_t QuadPart; struct { uint32_t LowPart; int32_t HighPart; }; } LARGE_INTEGER;
typedef union { uint64_t QuadPart; struct { uint32_t LowPart, HighPart; }; } ULARGE_INTEGER;
typedef struct { DWORD dwLowDateTime, dwHighDateTime; } FILETIME;
typedef struct SECURITY_ATTRIBUTES SECURITY_ATTRIBUTES;
typedef DWORD (*LPTHREAD_START_ROUTINE)(LPVOID);
typedef void (*LPFIBER_START_ROUTINE)(LPVOID);
#define WINAPI
#define CALLBACK
#define TRUE 1
#define FALSE 0
#define MAX_PATH 260
#define INFINITE 0xFFFFFFFFu
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define S_OK 0
#define SUCCEEDED(hr) ((HRESULT)(hr) >= 0)
#define FAILED(hr) ((HRESULT)(hr) < 0)
#define WAIT_OBJECT_0 0u
#define WAIT_TIMEOUT 258u
#define WAIT_FAILED 0xFFFFFFFFu
#define CREATE_SUSPENDED 4u
#define STACK_SIZE_PARAM_IS_A_RESERVATION 0x10000u
#define TIMER_ALL_ACCESS 0x1F0003u

#endif
