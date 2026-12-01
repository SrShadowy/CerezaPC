/* Host platform layer, POSIX: files, directories, file mappings, code pages and Windows-style paths (paths with / or
 * \, made POSIX in plat_posix_fs.c). Included only through plat.h. */
#ifndef RECOMP_PLAT_POSIX_FILES_H
#define RECOMP_PLAT_POSIX_FILES_H

#define FILE_ATTRIBUTE_DIRECTORY 0x10u
#define MOVEFILE_REPLACE_EXISTING 1u
typedef enum { GetFileExInfoStandard } GET_FILEEX_INFO_LEVELS;
typedef struct { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime; DWORD nFileSizeHigh, nFileSizeLow; } WIN32_FILE_ATTRIBUTE_DATA;
BOOL CreateDirectoryA(LPCSTR path, SECURITY_ATTRIBUTES *sa);
BOOL RemoveDirectoryA(LPCSTR path);
BOOL DeleteFileA(LPCSTR path);
BOOL MoveFileExA(LPCSTR from, LPCSTR to, DWORD flags);
BOOL GetFileAttributesExA(LPCSTR path, GET_FILEEX_INFO_LEVELS level, void *out);
DWORD GetTempPathA(DWORD n, LPSTR out);
char *_fullpath(char *out, const char *path, size_t n);

#define INVALID_FILE_ATTRIBUTES 0xFFFFFFFFu
#define FILE_ATTRIBUTE_READONLY 0x1u
#define FILE_ATTRIBUTE_NORMAL 0x80u
#define MOVEFILE_WRITE_THROUGH 8u
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 1u
#define FILE_SHARE_WRITE 2u
#define FILE_SHARE_DELETE 4u
#define CREATE_NEW 1u
#define CREATE_ALWAYS 2u
#define OPEN_EXISTING 3u
#define OPEN_ALWAYS 4u
#define TRUNCATE_EXISTING 5u
#define FILE_BEGIN 0u
#define FILE_CURRENT 1u
#define FILE_END 2u
#define FILE_FLAG_SEQUENTIAL_SCAN 0x08000000u
#define FILE_FLAG_WRITE_THROUGH 0x80000000u
#define ERROR_SUCCESS 0u
#define ERROR_FILE_NOT_FOUND 2u
#define ERROR_PATH_NOT_FOUND 3u
#define ERROR_ACCESS_DENIED 5u
#define ERROR_ALREADY_EXISTS 183u
#define ERROR_FILE_EXISTS 80u
#define ERROR_NO_MORE_FILES 18u
#define ERROR_TIMEOUT 1460u
#define SYNCHRONIZE 0x00100000u
#define CP_ACP 0u
#define CP_UTF8 65001u
typedef struct { ULONG_PTR Internal, InternalHigh; DWORD Offset, OffsetHigh; HANDLE hEvent; } OVERLAPPED;
typedef struct { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime; DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
                 char cFileName[MAX_PATH]; char cAlternateFileName[14]; } WIN32_FIND_DATAA;
typedef struct { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime; DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
                 WCHAR cFileName[MAX_PATH]; WCHAR cAlternateFileName[14]; } WIN32_FIND_DATAW;
HANDLE CreateFileA(LPCSTR path, DWORD access, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD disposition, DWORD flags, HANDLE tmpl);
HANDLE CreateFileW(LPCWSTR path, DWORD access, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD disposition, DWORD flags, HANDLE tmpl);
BOOL ReadFile(HANDLE h, LPVOID buf, DWORD n, DWORD *got, OVERLAPPED *ov);
BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD n, DWORD *put, OVERLAPPED *ov);
BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER to, LARGE_INTEGER *pos, DWORD how);
BOOL SetEndOfFile(HANDLE h);
BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER *size);
BOOL FlushFileBuffers(HANDLE h);
DWORD GetFileAttributesA(LPCSTR path);
BOOL SetFileAttributesA(LPCSTR path, DWORD attr);
#define MoveFileA(from, to) MoveFileExA((from), (to), 0)
BOOL CopyFileA(LPCSTR from, LPCSTR to, BOOL fail_if_exists);
HANDLE FindFirstFileA(LPCSTR pattern, WIN32_FIND_DATAA *fd);
BOOL FindNextFileA(HANDLE h, WIN32_FIND_DATAA *fd);
HANDLE FindFirstFileW(LPCWSTR pattern, WIN32_FIND_DATAW *fd);
BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW *fd);
BOOL FindClose(HANDLE h);
int MultiByteToWideChar(UINT cp, DWORD flags, LPCSTR in, int n, WCHAR *out, int cap);
int WideCharToMultiByte(UINT cp, DWORD flags, LPCWSTR in, int n, LPSTR out, int cap, LPCSTR dflt, BOOL *used);

/* file mappings, read-only (nvn_vk_store.c) */
#define PAGE_READONLY_MAP PAGE_READONLY
#define FILE_MAP_READ 4u
HANDLE CreateFileMappingA(HANDLE file, SECURITY_ATTRIBUTES *sa, DWORD prot, DWORD hi, DWORD lo, LPCSTR name);
LPVOID MapViewOfFile(HANDLE map, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T n);
BOOL UnmapViewOfFile(LPCVOID p);

/* descriptors and handles */
int _get_osfhandle_fd(HANDLE h);   /* the descriptor behind a file handle */
#define _fileno fileno
HANDLE plat_fd_handle(int fd);   /* a file handle for a descriptor the caller keeps (not closed by anyone) */
#define _get_osfhandle(fd) ((intptr_t)plat_fd_handle(fd))

/* paths as on Windows: \ is a separator, and a name that does not exist as written is looked up case-insensitively,
 * one component at a time (RomFS, mods and the runtime's own names are written in any case) */
const char *plat_path(const char *in, char *out, size_t n);
FILE *plat_fopen(const char *path, const char *mode);
#define fopen plat_fopen

#endif
