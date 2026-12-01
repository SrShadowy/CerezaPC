/* CerezaPC - nn::fs Save Data Journaling & Mount Lifecycle
 * Linux First: Pure POSIX, zero <windows.h> leakage.
 * Budget: <= 350 lines. */
#include <time.h>

#include "nnfs_internal.h"
#include "os_proc.h"               /* os_stdio_sync: fsync no Linux, _commit no PE (Fase 8.5) */

#define A0 (c->x[0])
#define A1 (c->x[1])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define STR(n) ((const char *)(uintptr_t)c->x[n])

static os_mutex_t g_commit_mutex = OS_MUTEX_INITIALIZER;

void make_parents(const char *path) {
    char tmp[MAX_PATH];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/' || *p == '\\') {
            char c = *p;
            *p = 0;
            os_dir_create(tmp);
            *p = c;
        }
    }
}

void remove_tree(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) { os_file_delete(dir); return; }
    struct dirent *de;
    char sub[MAX_PATH];
    while ((de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        snprintf(sub, sizeof sub, "%s/%s", dir, de->d_name);
        if (is_dir(sub)) remove_tree(sub);
        else os_file_delete(sub);
    }
    closedir(d);
    os_dir_delete(dir);
}

static void commit_lock(void) {
    os_mutex_lock(&g_commit_mutex);
}

static void commit_unlock(void) {
    os_mutex_unlock(&g_commit_mutex);
}

static void journal_list(FILE *j, const char *work, const char *rel) {
    char dir[MAX_PATH], sub[MAX_PATH];
    join(dir, work, rel);
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (rel[0]) snprintf(sub, sizeof sub, "%s/%s", rel, de->d_name);
        else snprintf(sub, sizeof sub, "%s", de->d_name);
        char full[MAX_PATH];
        join(full, work, sub);
        if (is_dir(full)) {
            fprintf(j, "M\t%s\n", sub);
            journal_list(j, work, sub);
        } else {
            fprintf(j, "F\t%s\n", sub);                /* its data goes to the disk in journal_sync, outside the file lock */
        }
    }
    closedir(d);
}

/* every file the journal names (F lines, under its W folder) flushed to the disk, before the marker makes the commit
 * count: a crash after the marker then finds all the data. Needs only the journal's paths, so no file lock. */
static void journal_sync(const char *journal) {
    char line[MAX_PATH + 8], work[MAX_PATH] = "", full[MAX_PATH];
    FILE *j = fopen(journal, "r");
    if (!j) return;
    while (fgets(line, sizeof line, j)) {
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        if (len < 3) continue;
        if (line[0] == 'W') snprintf(work, sizeof work, "%s", line + 2);
        if (line[0] != 'F' || !work[0]) continue;
        join(full, work, line + 2);
        intptr_t f = os_file_open(full, OS_FILE_WRITE);
        if (f != OS_INVALID_FILE) {
            os_file_flush(f);
            os_file_close(f);
        }
    }
    fclose(j);
}

static int journal_apply(const char *marker) {
    char line[MAX_PATH + 8], work[MAX_PATH] = "", root[MAX_PATH] = "", a[MAX_PATH], b[MAX_PATH];
    FILE *j = fopen(marker, "r");
    int n = 0;
    if (!j) return -1;
    while (fgets(line, sizeof line, j)) {
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        if (len < 3) continue;
        const char *arg = line + 2;
        if (line[0] == 'W') snprintf(work, sizeof work, "%s", arg);
        else if (line[0] == 'R') snprintf(root, sizeof root, "%s", arg);
        else if (!root[0] || !work[0]) continue;
        else if (line[0] == 'D') {
            join(a, root, arg);
            if (is_dir(a)) remove_tree(a);
            else os_file_delete(a);
            n++;
        } else if (line[0] == 'M') {
            join(a, root, arg);
            make_parents(a);
            os_dir_create(a);
        } else if (line[0] == 'F') {
            join(a, work, arg);
            join(b, root, arg);
            if (exists(a)) {
                make_parents(b);
                if (os_file_rename(a, b) != 0) {
                    fclose(j);
                    return -2;
                }
            }
            n++;
        }
    }
    fclose(j);
    os_file_delete(marker);
    return n;
}

void journal_recover(const char *root) {
    char marker[MAX_PATH], path[MAX_PATH];
    commit_lock();
    snprintf(marker, sizeof marker, "%s.commit", root);
    if (exists(marker)) {
        int n = journal_apply(marker);
        printf("nn::fs: commit of %s rolled forward (%d changes)\n", root, n);
    }
    char parent[MAX_PATH];
    snprintf(parent, sizeof parent, "%s", root);
    char *s = strrchr(parent, '/');
    const char *prefix = root;
    if (s) {
        *s = 0;
        prefix = s + 1;
    } else strcpy(parent, ".");

    DIR *d = opendir(parent);
    if (d) {
        struct dirent *de;
        size_t plen = strlen(prefix);
        while ((de = readdir(d))) {
            if (strncmp(de->d_name, prefix, plen) != 0 || de->d_name[plen] != '.') continue;
            const char *ext = strrchr(de->d_name, '.');
            const char *kind = (ext && ext - 5 >= de->d_name && !strncmp(ext - 5, ".work", 5)) ? "work" :
                               (ext && ext - 8 >= de->d_name && !strncmp(ext - 8, ".journal", 8)) ? "journal" : NULL;
            if (!kind) continue;
            unsigned long pid = strtoul(ext + 1, NULL, 10);
            if (!pid || pid == (unsigned long)os_get_pid() || os_is_process_alive((uint32_t)pid)) continue;
            snprintf(path, sizeof path, "%s/%s", parent, de->d_name);
            if (is_dir(path)) remove_tree(path);
            else os_file_delete(path);
        }
        closedir(d);
    }
    commit_unlock();
}

uint32_t mount_add(const char *name, int kind, const char *root) {
    Mount *m = NULL;
    size_t n = name ? strlen(name) : 0;
    if (!n || n >= sizeof m->name) return RESULT_GENERIC_FAILURE;
    fs_lock();
    if (mount_find(name, n)) {
        fs_unlock();
        return RESULT_MOUNT_NAME_EXISTS;
    }
    for (int i = 0; i < MOUNT_MAX && !m; i++) {
        if (!g_mounts[i].kind) m = &g_mounts[i];
    }
    if (!m) {
        fs_unlock();
        return RESULT_GENERIC_FAILURE;
    }
    memset(m, 0, sizeof *m);
    strcpy(m->name, name);
    snprintf(m->root, MAX_PATH, "%s", root);
    if (kind != MK_ROM) {
        snprintf(m->work, MAX_PATH, "%s.work.%lu", root, (unsigned long)os_get_pid());
        remove_tree(m->work);
        os_dir_create(m->work);
    }
    m->kind = kind;
    fs_unlock();
    return 0;
}

uint32_t fs_mount_plain(const char *name, const char *host_dir) {
    fs_roots();
    return mount_add(name, MK_PLAIN, host_dir);
}

void save_dir(char *dir, const char *leaf) {
    fs_roots();
    snprintf(dir, MAX_PATH, "%s/%s", g_user_root, leaf);
}

int save_exists(void) {
    char dir[MAX_PATH];
    save_dir(dir, "save");
    return is_dir(dir);
}

void fs_MountRom(Ctx *c) {
    fs_roots();
    uint32_t r = mount_add(STR(0), MK_ROM, g_rom_root);
    RET(r);
}

void fs_MountSaveData(Ctx *c) {
    char dir[MAX_PATH];
    save_dir(dir, "save");
    if (!save_exists()) {
        RET(RESULT_TARGET_NOT_FOUND);
        return;
    }
    journal_recover(dir);
    uint32_t r = mount_add(STR(0), MK_SAVE, dir);
    RET(r);
}

void fs_Unmount(Ctx *c) {
    const char *name = STR(0);
    fs_lock();
    Mount *m = name ? mount_find(name, strlen(name)) : NULL;
    if (m) {
        fs_close_mount_files(m);
        if (m->work[0]) remove_tree(m->work);
        tomb_clear(m);
        m->kind = 0;
    }
    fs_unlock();
    RET(0);
}

void fs_EnsureSaveData(Ctx *c) {
    char dir[MAX_PATH];
    save_dir(dir, "save");
    RET(os_dir_create(dir) == 0 ? 0 : RESULT_GENERIC_FAILURE);
}

void fs_IsSaveDataExisting(Ctx *c) {
    RET(save_exists());
}

static double commit_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

void fs_Commit(Ctx *c) {
    const char *name = STR(0);
    char journal[MAX_PATH], marker[MAX_PATH];
    fs_lock();
    Mount *m = name ? mount_find(name, strlen(name)) : NULL;
    if (!m) {
        fs_unlock();
        RET(RESULT_NOT_MOUNTED);
        return;
    }
    if (m->kind == MK_ROM) {
        fs_unlock();
        RET(0);
        return;
    }
    double t0 = commit_ms(), t_sync = 0.0, t_locked;
    commit_lock();
    snprintf(journal, sizeof journal, "%s.journal.%lu", m->root, (unsigned long)os_get_pid());
    snprintf(marker, sizeof marker, "%s.commit", m->root);
    FILE *j = fopen(journal, "w");
    int ok = (j != NULL), changes = -1;
    if (ok) {
        fprintf(j, "W\t%s\nR\t%s\n", m->work, m->root);
        for (int i = 0; i < m->tomb_n; i++) fprintf(j, "D\t%s\n", m->tomb[i]);
        journal_list(j, m->work, "");
        ok = fflush(j) == 0;
    }
    if (ok) tomb_clear(m);                           /* in the journal now: it deletes them, even after a crash */
    /* The fsyncs (70 ms measured on btrfs, mostly the save files) and the rest need only paths: the file lock goes now, so the game's other
     * reads (area streaming) do not wait for the disk. commit_lock stays: commits never overlap. Lock order stays
     * fs_lock -> commit_lock (fs_lock is not taken again below). */
    fs_unlock();
    t_locked = commit_ms() - t0;
    if (j) {
        double ts0 = commit_ms();
        if (ok) journal_sync(journal);
        ok = ok && os_stdio_sync(j) == 0;
        t_sync = commit_ms() - ts0;
        fclose(j);
    }
    if (ok) ok = (rename(journal, marker) == 0);
    if (ok) {
        changes = journal_apply(marker);
        ok = (changes >= 0);
    }
    commit_unlock();
    printf("[%s] [FS] commit of %s: %d files changed, %.1f ms in all, %.1f ms with the file lock held (fsync %.1f ms, "
           "outside it)%s\n", ok ? "INFO " : "ERROR", name, changes, commit_ms() - t0, t_locked, t_sync,
           ok ? "" : ": FAILED");
    RET(ok ? 0 : RESULT_GENERIC_FAILURE);
}

static uint32_t romfs_buckets(uint32_t n) {
    if (n < 3) return 3;
    if (n < 19) return n | 1;
    while (n % 2 == 0 || n % 3 == 0 || n % 5 == 0 || n % 7 == 0 ||
           n % 11 == 0 || n % 13 == 0 || n % 17 == 0) n++;
    return n;
}

static void romfs_walk(const char *dir, uint32_t *dirs, uint32_t *files,
                       uint64_t *dir_bytes, uint64_t *file_bytes) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        size_t len = strlen(de->d_name);
        char sub[MAX_PATH];
        snprintf(sub, sizeof sub, "%s/%s", dir, de->d_name);
        if (is_dir(sub)) {
            (*dirs)++;
            *dir_bytes += 0x18 + (uint64_t)((len + 3) & ~3);
            romfs_walk(sub, dirs, files, dir_bytes, file_bytes);
        } else {
            (*files)++;
            *file_bytes += 0x20 + (uint64_t)((len + 3) & ~3);
        }
    }
    closedir(d);
}

void fs_QueryMountRomCacheSize(Ctx *c) {
    uint32_t dirs = 1, files = 0;
    uint64_t dir_bytes = 0x18, file_bytes = 0;
    fs_roots();
    romfs_walk(g_rom_root, &dirs, &files, &dir_bytes, &file_bytes);
    for (int i = 0; i < g_rom_mods; i++) {
        romfs_walk(g_rom_mod[i], &dirs, &files, &dir_bytes, &file_bytes);
    }
    uint64_t size = 4ull * romfs_buckets(dirs) + dir_bytes + 4ull * romfs_buckets(files) + file_bytes;
    wr64(A0, size);
    RET(0);
}
