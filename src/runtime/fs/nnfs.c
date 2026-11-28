/* CerezaPC - nn::fs Core HLE Dispatch & Entrypoint
 * Linux First: Pure POSIX, zero <windows.h> leakage.
 * Budget: <= 300 lines. */
#include "nnfs_internal.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define A4 (c->x[4])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define STR(n) ((const char *)(uintptr_t)c->x[n])

Mount g_mounts[MOUNT_MAX];
char g_rom_root[MAX_PATH];
char g_user_root[MAX_PATH];

static pthread_mutex_t g_fs_mutex = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
static struct { intptr_t h; int mode; Mount *mount; } g_open[OPEN_MAX];

void fs_lock(void) { pthread_mutex_lock(&g_fs_mutex); }
void fs_unlock(void) { pthread_mutex_unlock(&g_fs_mutex); }

void fs_close_mount_files(Mount *m) {
    for (int i = 0; i < OPEN_MAX; i++) {
        if (g_open[i].h && g_open[i].mount == m) {
            pkz_open_close(g_open[i].h);
            prompt_swap_close(g_open[i].h);
            os_file_close(g_open[i].h);
            g_open[i].h = 0;
        }
    }
}

void fs_roots(void) {
    if (g_rom_root[0]) return;
    const char *env = getenv("WT_ROMFS"), *user = getenv("WT_USERDATA");
    if (!env || !env[0]) {
        if (access("targets/romfs", F_OK) == 0) env = "targets/romfs";
        else if (access("romfs", F_OK) == 0) env = "romfs";
    }
    strncpy(g_rom_root, (env && env[0]) ? env : "../romfs", MAX_PATH - 1);
    strncpy(g_user_root, (user && user[0]) ? user : "../userdata", MAX_PATH - 1);
    os_dir_create(g_user_root);
    rom_mods_init();
}

void join(char *out, const char *root, const char *rel) {
    if (rel && rel[0]) snprintf(out, MAX_PATH, "%s/%s", root, rel);
    else snprintf(out, MAX_PATH, "%s", root);
}

int is_dir(const char *p) { return os_dir_exists(p); }
int exists(const char *p) { return os_path_exists(p); }

void open_remember(intptr_t h, int mode, Mount *m) {
    fs_lock();
    for (int i = 0; i < OPEN_MAX; i++) {
        if (!g_open[i].h) {
            g_open[i].h = h; g_open[i].mode = mode; g_open[i].mount = m;
            break;
        }
    }
    fs_unlock();
}

int open_mode(intptr_t h, int forget) {
    int mode = 7;
    fs_lock();
    for (int i = 0; i < OPEN_MAX; i++) {
        if (g_open[i].h == h) {
            mode = g_open[i].mode;
            if (forget) g_open[i].h = 0;
            break;
        }
    }
    fs_unlock();
    return mode;
}

static int file_copy(const char *src, const char *dst) {
    intptr_t in = os_file_open(src, OS_FILE_READ);
    if (in == OS_INVALID_FILE) return 0;
    intptr_t out = os_file_open(dst, OS_FILE_WRITE | OS_FILE_CREATE | OS_FILE_TRUNCATE);
    if (out == OS_INVALID_FILE) { os_file_close(in); return 0; }
    char buf[65536];
    int64_t n;
    while ((n = os_file_read(in, buf, sizeof(buf))) > 0) {
        if (os_file_write(out, buf, (size_t)n) != n) {
            os_file_close(in); os_file_close(out); return 0;
        }
    }
    os_file_close(in);
    os_file_close(out);
    return 1;
}

static void fs_OpenFile(Ctx *c) {
    char rel[MAX_PATH], path[MAX_PATH];
    Mount *m = NULL;
    intptr_t h = OS_INVALID_FILE;
    int write = (A2 & 2) != 0;
    PkzView *view = NULL;
    fs_lock();
    uint32_t r = split_path(STR(1), &m, rel);
    if (!r && write && m->kind == MK_ROM) r = RESULT_PERMISSION_DENIED;
    if (!r) {
        int found = view_path(m, rel, path) && !is_dir(path);
        if (found && m->kind == MK_ROM && (view = pkz_view_for(rel))) strcpy(path, view->part[0].path);
        if (!found) r = RESULT_PATH_NOT_FOUND;
        else if (write && m->work[0]) {
            char w[MAX_PATH];
            join(w, m->work, rel);
            if (strcasecmp(w, path) != 0) {
                make_parents(w);
                if (!file_copy(path, w)) r = RESULT_GENERIC_FAILURE;
            }
            strcpy(path, w);
        }
    }
    fs_unlock();
    if (!r) {
        h = os_file_open(path, OS_FILE_READ | (write ? OS_FILE_WRITE : 0));
        if (h == OS_INVALID_FILE) r = RESULT_PATH_NOT_FOUND;
        else if (view && !pkz_open_add(h, view)) {
            os_file_close(h);
            r = RESULT_GENERIC_FAILURE;
        }
    }
    if (r) { wr64(A0, 0); RET(r); return; }
    open_remember(h, (int)(A2 & 7), m);
    if (!r && m->kind == MK_ROM && g_rom_mods && strncasecmp(path, m->root, strlen(m->root)) != 0) {
        prompt_swap_open(h, path);
    }
    wr64(A0, (uint64_t)h);
    RET(0);
}

static void fs_CloseFile(Ctx *c) {
    if (A0) {
        open_mode((intptr_t)A0, 1);
        prompt_swap_close((intptr_t)A0);
        pkz_open_close((intptr_t)A0);
        os_file_close((intptr_t)A0);
    }
    RET(0);
}

uint64_t read_at(intptr_t h, int64_t offset, void *buf, uint64_t size) {
    PkzOpen *o = pkz_open_of(h);
    uint64_t total = o ? pkz_view_read(o, (uint64_t)offset, buf, size) : read_host(h, (uint64_t)offset, buf, size);
    prompt_swap_read(h, (uint64_t)offset, (uint8_t *)buf, total);
    for (uint64_t off = 0; off < total; off += 4096 - (((uintptr_t)buf + off) & 4095)) {
        volatile uint8_t *q = (volatile uint8_t *)buf + off;
        *q = *q;
    }
    return total;
}

static void fs_ReadFile(Ctx *c) {
    uint64_t got = read_at((intptr_t)A0, (int64_t)A1, (void *)(uintptr_t)A2, A3);
    RET(got == A3 ? 0 : RESULT_OUT_OF_RANGE);
}

static void fs_ReadFileCount(Ctx *c) {
    uint64_t got = read_at((intptr_t)A1, (int64_t)A2, (void *)(uintptr_t)A3, A4);
    wr64(A0, got);
    RET(0);
}

static void fs_WriteFile(Ctx *c) {
    int mode = open_mode((intptr_t)A0, 0);
    if (!(mode & 2)) { RET(RESULT_WRITE_NOT_PERMITTED); return; }
    int64_t sz = os_file_size((intptr_t)A0);
    if (!(mode & 4) && sz >= 0 && (int64_t)(A1 + A3) > sz) { RET(RESULT_NO_APPEND); return; }
    if (A3 && os_file_pwrite((intptr_t)A0, (const void *)(uintptr_t)A2, (size_t)A3, (int64_t)A1) < 0) {
        RET(RESULT_GENERIC_FAILURE); return;
    }
    if (A4 && (rd32(A4) & 1)) os_file_flush((intptr_t)A0);
    RET(0);
}

static void fs_FlushFile(Ctx *c) { os_file_flush((intptr_t)A0); RET(0); }
static void fs_SetFileSize(Ctx *c) {
    if (!(open_mode((intptr_t)A0, 0) & 2)) { RET(RESULT_WRITE_NOT_PERMITTED); return; }
    RET(os_file_truncate((intptr_t)A0, (int64_t)A1) == 0 ? 0 : RESULT_GENERIC_FAILURE);
}

static void fs_GetFileSize(Ctx *c) {
    int64_t sz = os_file_size((intptr_t)A1);
    PkzOpen *o = pkz_open_of((intptr_t)A1);
    if (o) sz = (int64_t)o->v->vsize;
    wr64(A0, sz >= 0 ? (uint64_t)sz : 0);
    RET(sz >= 0 ? 0 : RESULT_GENERIC_FAILURE);
}

static uint32_t create_target(const char *guest, Mount **mount, char *rel, char *path) {
    char host[MAX_PATH];
    uint32_t r = split_path(guest, mount, rel);
    if (r) return r;
    if ((*mount)->kind == MK_ROM) return RESULT_PERMISSION_DENIED;
    if (!rel[0] || view_path(*mount, rel, host)) return RESULT_PATH_ALREADY_EXISTS;
    join(path, (*mount)->work, rel);
    make_parents(path);
    return 0;
}

static void fs_CreateFile(Ctx *c) {
    char rel[MAX_PATH], path[MAX_PATH];
    Mount *m;
    fs_lock();
    uint32_t r = create_target(STR(0), &m, rel, path);
    if (!r) {
        intptr_t h = os_file_open(path, OS_FILE_WRITE | OS_FILE_CREATE | OS_FILE_TRUNCATE);
        if (h == OS_INVALID_FILE) r = RESULT_GENERIC_FAILURE;
        else {
            os_file_truncate(h, (int64_t)A1);
            os_file_close(h);
        }
    }
    fs_unlock();
    RET(r);
}

static void fs_DeleteFile(Ctx *c) {
    char rel[MAX_PATH], path[MAX_PATH], w[MAX_PATH];
    Mount *m;
    fs_lock();
    uint32_t r = split_path(STR(0), &m, rel);
    if (!r && m->kind == MK_ROM) r = RESULT_PERMISSION_DENIED;
    if (!r && (!view_path(m, rel, path) || is_dir(path))) r = RESULT_PATH_NOT_FOUND;
    if (!r) {
        join(w, m->work, rel);
        if (exists(w)) os_file_delete(w);
    }
    fs_unlock();
    RET(r);
}

static void fs_CreateDirectory(Ctx *c) {
    char rel[MAX_PATH], path[MAX_PATH];
    Mount *m;
    fs_lock();
    uint32_t r = create_target(STR(0), &m, rel, path);
    if (!r && os_dir_create(path) != 0) r = RESULT_GENERIC_FAILURE;
    fs_unlock();
    RET(r);
}

static void fs_GetEntryType(Ctx *c) {
    char rel[MAX_PATH], path[MAX_PATH];
    Mount *m;
    fs_lock();
    uint32_t r = split_path(STR(1), &m, rel);
    if (!r && !view_path(m, rel, path)) r = RESULT_PATH_NOT_FOUND;
    fs_unlock();
    if (r) { RET(r); return; }
    wr32(A0, is_dir(path) ? 0 : 1);
    RET(0);
}

static void fs_OpenDirectory(Ctx *c) { wr64(A0, 0); RET(RESULT_PATH_NOT_FOUND); }
static void fs_ok(Ctx *c) { RET(0); }
static void keep(Ctx *c) { (void)c; }

#define FS(n) "_ZN2nn2fs" n
#define AC(n) "_ZN2nn7account" n
#define NI(n) "_ZN2nn4nifm" n
static const ImportDef fs_imports[] = {
    {FS("8MountRomEPKcPvm"), fs_MountRom}, {FS("13MountSaveDataEPKcRKNS_7account3UidE"), fs_MountSaveData},
    {FS("7UnmountEPKc"), fs_Unmount}, {FS("22QueryMountRomCacheSizeEPm"), fs_QueryMountRomCacheSize},
    {FS("14EnsureSaveDataERKNS_7account3UidE"), fs_EnsureSaveData},
    {FS("8MountRomEPKc"), fs_MountRom}, {FS("18IsSaveDataExistingENS_13ApplicationIdERKNS_7account3UidE"), fs_IsSaveDataExisting},
    {FS("9FlushFileENS0_10FileHandleE"), fs_FlushFile}, {FS("11SetFileSizeENS0_10FileHandleEl"), fs_SetFileSize},
    {FS("14CommitSaveDataEPKc"), fs_Commit},
    {FS("8OpenFileEPNS0_10FileHandleEPKci"), fs_OpenFile}, {FS("9CloseFileENS0_10FileHandleE"), fs_CloseFile},
    {FS("8ReadFileENS0_10FileHandleElPvm"), fs_ReadFile}, {FS("8ReadFileEPmNS0_10FileHandleElPvm"), fs_ReadFileCount},
    {FS("9WriteFileENS0_10FileHandleElPKvmRKNS0_11WriteOptionE"), fs_WriteFile}, {FS("11GetFileSizeEPlNS0_10FileHandleE"), fs_GetFileSize},
    {FS("10CreateFileEPKcl"), fs_CreateFile}, {FS("10DeleteFileEPKc"), fs_DeleteFile},
    {FS("12GetEntryTypeEPNS0_18DirectoryEntryTypeEPKc"), fs_GetEntryType}, {FS("13OpenDirectoryEPNS0_15DirectoryHandleEPKci"), fs_OpenDirectory},
    {AC("10InitializeEv"), fs_ok}, {AC("22TryOpenPreselectedUserEPNS0_10UserHandleE"), acc_TryOpenPreselectedUser},
    {AC("9CloseUserERKNS0_10UserHandleE"), acc_CloseUser},
    {AC("13PushOpenUsersEv"), keep}, {AC("12PopOpenUsersEPiPNS0_10UserHandleEi"), acc_PopOpenUsers},
    {AC("8OpenUserEPNS0_10UserHandleERKNS0_3UidE"), acc_OpenUser},
    {AC("16ShowUserSelectorEPNS0_3UidERKNS0_21UserSelectionSettingsE"), acc_ShowUserSelector},
    {AC("9GetUserIdEPNS0_3UidERKNS0_10UserHandleE"), acc_GetUserId}, {AC("11GetNicknameEPNS0_8NicknameERKNS0_3UidE"), acc_GetNickname},
    {AC("36EnsureNetworkServiceAccountAvailableERKNS0_10UserHandleE"), acc_unavailable},
    {AC("12AsyncContextC1Ev"), keep}, {AC("12AsyncContextD1Ev"), keep},
    {AC("12AsyncContext9GetResultEv"), acc_unavailable},
    {NI("10InitializeEv"), fs_ok}, {NI("18IsNetworkAvailableEv"), nifm_false},
    {NI("27SubmitNetworkRequestAndWaitEv"), keep}, {NI("20CancelNetworkRequestEv"), keep},
};

void register_fs_imports(void) {
    register_imports(fs_imports, (int)(sizeof fs_imports / sizeof fs_imports[0]));
}
