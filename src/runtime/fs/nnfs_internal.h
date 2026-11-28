/* CerezaPC - nn::fs internal contracts and types
 * Linux First: Pure POSIX, zero <windows.h> leakage. Budget: <= 120 lines. */
#ifndef CEREZAPC_NNFS_INTERNAL_H
#define CEREZAPC_NNFS_INTERNAL_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <limits.h>
#include <dirent.h>
#include <pthread.h>
#include "runtime.h"
#include "hostrt.h"
#include "os_file.h"
#include "os_sync.h"

#ifndef MAX_PATH
#define MAX_PATH 260
#endif

#define RESULT_PATH_NOT_FOUND       0x202u
#define RESULT_PATH_ALREADY_EXISTS  0x402u
#define RESULT_DIRECTORY_NOT_EMPTY  0xe02u
#define RESULT_MOUNT_NAME_EXISTS    0x7802u
#define RESULT_TARGET_NOT_FOUND     0x7d402u
#define RESULT_OUT_OF_RANGE         0x177a02u
#define RESULT_NO_APPEND            0x307202u
#define RESULT_READ_NOT_PERMITTED   0x307402u
#define RESULT_WRITE_NOT_PERMITTED  0x307602u
#define RESULT_PERMISSION_DENIED    0x320002u
#define RESULT_WRITE_FILE_OPEN      0x327202u
#define RESULT_NOT_MOUNTED          0x35f202u
#define RESULT_GENERIC_FAILURE      0x3e802u

enum { MK_ROM = 1, MK_SAVE, MK_CACHE, MK_PLAIN };

typedef struct {
    char name[16];
    int kind;
    char root[MAX_PATH];
    char work[MAX_PATH];
    char **tomb;
    int tomb_n;
} Mount;

#define MOUNT_MAX 8
#define OPEN_MAX 1024
#define ROM_MOD_MAX 16
#define FS_DIR_ROOTS (ROM_MOD_MAX + 2)

typedef struct { const char *name, *codec; uint64_t size, off, csize; int part; } PkzEnt;
typedef struct { char *path; uint64_t voff, size; } PkzPart;
typedef struct { char rel[64]; uint8_t *head; uint64_t head_len, vsize; PkzPart *part; int nparts; } PkzView;
typedef struct { intptr_t h; PkzView *v; intptr_t src; int src_part; } PkzOpen;

extern Mount g_mounts[MOUNT_MAX];
extern char g_rom_root[MAX_PATH];
extern char g_user_root[MAX_PATH];
extern char g_rom_mod[ROM_MOD_MAX][MAX_PATH];
extern int g_rom_mods;
extern char g_prompt_root[MAX_PATH];
extern int g_prompt_swap;

void fs_lock(void);
void fs_unlock(void);
void fs_roots(void);
void join(char *out, const char *root, const char *rel);
int is_dir(const char *p);
int exists(const char *p);
void make_parents(const char *path);
void remove_tree(const char *dir);
Mount *mount_find(const char *name, size_t n);
uint32_t split_path(const char *guest, Mount **mount, char *rel);
int view_path(Mount *m, const char *rel, char *out);
uint32_t mount_add(const char *name, int kind, const char *root);
uint32_t fs_mount_plain(const char *name, const char *host_dir);
void save_dir(char *dir, const char *leaf);
int save_exists(void);
void rom_mods_init(void);
int fs_rom_hidden(const char *guest_dir, const char *name);
int fs_rom_mod_serves(const char *rel, const char *mod);
int fs_dir_roots(const char *guest, char roots[][MAX_PATH], uint32_t *result);
int fs_dir_hidden(const char *guest_dir, const char *name);
uint32_t fs_delete_directory(const char *guest);
void tomb_clear(Mount *m);

PkzView *pkz_view_for(const char *rel);
int pkz_top(const char *name);
void pkz_views_build(const char *dir);
int pkz_open_add(intptr_t h, PkzView *v);
PkzOpen *pkz_open_of(intptr_t h);
void pkz_open_close(intptr_t h);
uint64_t pkz_view_read(PkzOpen *o, uint64_t off, uint8_t *buf, uint64_t size);
uint64_t read_host(intptr_t h, uint64_t pos, void *buf, uint64_t size);
void prompt_swap_open(intptr_t h, const char *path);
void prompt_swap_read(intptr_t h, uint64_t off, uint8_t *buf, uint64_t got);
void prompt_swap_close(intptr_t h);
void open_remember(intptr_t h, int mode, Mount *m);
int open_mode(intptr_t h, int forget);
void fs_close_mount_files(Mount *m);
uint64_t read_at(intptr_t h, int64_t offset, void *buf, uint64_t size);
void fs_MountRom(Ctx *c); void fs_MountSaveData(Ctx *c); void fs_Unmount(Ctx *c);
void fs_QueryMountRomCacheSize(Ctx *c); void fs_EnsureSaveData(Ctx *c);
void fs_IsSaveDataExisting(Ctx *c); void fs_Commit(Ctx *c);
void acc_TryOpenPreselectedUser(Ctx *c); void acc_CloseUser(Ctx *c);
void acc_PopOpenUsers(Ctx *c); void acc_OpenUser(Ctx *c);
void acc_ShowUserSelector(Ctx *c); void acc_GetUserId(Ctx *c);
void acc_GetNickname(Ctx *c); void acc_unavailable(Ctx *c); void nifm_false(Ctx *c);

#endif /* CEREZAPC_NNFS_INTERNAL_H */
