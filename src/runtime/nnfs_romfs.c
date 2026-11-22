/* CerezaPC - nn::fs RomFS LayeredFS & Path Resolution
 * Linux First: Pure POSIX, zero <windows.h> leakage.
 * Budget: <= 450 lines. */
#include <sys/mman.h>
#include "nnfs_internal.h"
#include "nnpad.h"

char g_rom_mod[ROM_MOD_MAX][MAX_PATH];
int g_rom_mods;
char g_prompt_root[MAX_PATH];
int g_prompt_swap;

static int mod_cmp(const void *a, const void *b) {
    return strcasecmp(*(char *const *)a, *(char *const *)b);
}

static int mod_family(const char *name) {
    char w[64];
    int n = 0, fam = 0;
    for (const char *p = name; ; p++) {
        int alnum = *p && (isalnum((unsigned char)*p));
        if (alnum && n < 63) {
            w[n++] = (char)tolower((unsigned char)*p);
            continue;
        }
        w[n] = 0;
        if (n) {
            static const char *const ps[] = {
                "ds4", "ds5", "dualshock", "dualsense", "playstation", "ps4", "ps5"
            };
            for (size_t i = 0; i < sizeof ps / sizeof ps[0]; i++) {
                if (!strncmp(w, ps[i], strlen(ps[i]))) fam = 2;
            }
            if (!strcmp(w, "ps")) fam = 2;
            if (!strncmp(w, "xbox", 4)) fam = 3;
        }
        n = 0;
        if (!*p) break;
    }
    return fam;
}

static void mods_ini_path(char *out) {
    const char *c = getenv("WT_CONFIG"), *g = getenv("WT_GRAPHICS_CONFIG");
    const char *f = (c && c[0]) ? c : ((g && g[0]) ? g : NULL);
    char tmp[MAX_PATH];
    if (f) {
        snprintf(tmp, sizeof tmp, "%s", f);
        char *s = strrchr(tmp, '/'), *s2 = strrchr(tmp, '\\');
        if (s2 > s) s = s2;
        if (s) {
            *s = 0;
            snprintf(out, MAX_PATH, "%s/mods.ini", tmp);
        } else snprintf(out, MAX_PATH, "mods.ini");
        return;
    }
    ssize_t len = readlink("/proc/self/exe", tmp, sizeof(tmp) - 1);
    if (len > 0) tmp[len] = 0;
    else tmp[0] = 0;
    char *s = strrchr(tmp, '/'), *s2 = strrchr(tmp, '\\');
    if (s2 > s) s = s2;
    if (s) *s = 0;
    snprintf(out, MAX_PATH, "%s/../config/mods.ini", tmp);
}

static void mods_ini_get(const char *text, const char *sect, const char *key, char *out, size_t on) {
    char cur[64] = "";
    out[0] = 0;
    for (const char *l = text; l && *l; ) {
        const char *e = strchr(l, '\n');
        size_t n = e ? (size_t)(e - l) : strlen(l);
        char line[512];
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, l, n);
        line[n] = 0;
        l = e ? e + 1 : NULL;
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        size_t k = strlen(p);
        while (k && (p[k - 1] == '\r' || p[k - 1] == ' ' || p[k - 1] == '\t')) p[--k] = 0;
        if (!*p || *p == ';' || *p == '#') continue;
        if (*p == '[') {
            char *r = strchr(p, ']');
            if (r) *r = 0;
            snprintf(cur, sizeof cur, "%s", p + 1);
            continue;
        }
        char *eq = strchr(p, '=');
        if (!eq || strcasecmp(cur, sect) != 0) continue;
        *eq = 0;
        char *v = eq + 1;
        for (char *q = eq; q > p && (q[-1] == ' ' || q[-1] == '\t'); ) *--q = 0;
        if (strcasecmp(p, key) != 0) continue;
        while (*v == ' ' || *v == '\t') v++;
        for (char *q = v; *q; q++) {
            if ((*q == ';' || *q == '#') && q > v && (q[-1] == ' ' || q[-1] == '\t')) {
                *q = 0;
                break;
            }
        }
        k = strlen(v);
        while (k && (v[k - 1] == ' ' || v[k - 1] == '\t')) v[--k] = 0;
        snprintf(out, on, "%s", v);
    }
}

static int find_romfs(const char *mod, char *out) {
    snprintf(out, MAX_PATH, "%s/romfs", mod);
    if (is_dir(out)) return 1;
    DIR *d = opendir(mod);
    if (!d) return 0;
    struct dirent *de;
    int found = 0;
    while (!found && (de = readdir(d))) {
        if (de->d_name[0] == '.') continue;
        snprintf(out, MAX_PATH, "%s/%s/romfs", mod, de->d_name);
        found = is_dir(out);
    }
    closedir(d);
    return found;
}

static void prompt_places_by_letter(void) {
    uint32_t *t = (uint32_t *)(uintptr_t)0x7101464340ull;
    static const uint32_t sw[4] = {0x40, 0x80, 0x10, 0x20};
    static const uint32_t letter[4] = {0x80, 0x40, 0x20, 0x10};
    if (memcmp(t, sw, sizeof sw) != 0) return;
    uintptr_t page = (uintptr_t)t & ~(4095ull);
    mprotect((void *)page, 4096, PROT_READ | PROT_WRITE);
    memcpy(t, letter, sizeof letter);
    mprotect((void *)page, 4096, PROT_READ | PROT_EXEC);
}

void rom_mods_init(void) {
    const char *env = getenv("WT_MODS");
    char dir[MAX_PATH], tmp[MAX_PATH], ini_path[MAX_PATH], want[2][MAX_PATH];
    if (env && (!strcasecmp(env, "none") || !strcmp(env, "0"))) return;
    if (env && env[0]) {
        snprintf(tmp, sizeof tmp, "%s", env);
    } else {
        ssize_t len = readlink("/proc/self/exe", tmp, sizeof(tmp) - 1);
        if (len > 0) tmp[len] = 0; else tmp[0] = 0;
        char *s = strrchr(tmp, '/'), *s2 = strrchr(tmp, '\\');
        if (s2 > s) s = s2;
        if (s) *s = 0;
        strncat(tmp, "/../mods", sizeof tmp - strlen(tmp) - 1);
    }
    if (!realpath(tmp, dir)) snprintf(dir, sizeof dir, "%s", tmp);
    if (!is_dir(dir)) return;

    char *names[64];
    int n = 0;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) && n < 64) {
        if (de->d_name[0] != '.') names[n++] = strdup(de->d_name);
    }
    closedir(d);
    qsort(names, (size_t)n, sizeof names[0], mod_cmp);

    mods_ini_path(ini_path);
    char *ini = NULL;
    FILE *f = fopen(ini_path, "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        ini = calloc(1, (size_t)(sz > 0 ? sz : 0) + 1);
        if (ini && sz > 0) fread(ini, 1, (size_t)sz, f);
        fclose(f);
    }
    mods_ini_get(ini ? ini : "", "prompts", "playstation", want[0], MAX_PATH);
    mods_ini_get(ini ? ini : "", "prompts", "xbox", want[1], MAX_PATH);

    char roots[64][MAX_PATH], prompt[MAX_PATH] = "";
    int nroots = 0, chosen = -1;
    for (int i = 0; i < n; i++) {
        char val[32], mod[MAX_PATH], romfs[MAX_PATH];
        snprintf(mod, sizeof mod, "%s/%s", dir, names[i]);
        if (!find_romfs(mod, romfs)) continue;
        mods_ini_get(ini ? ini : "", "mods", names[i], val, sizeof val);
        if (!strcasecmp(val, "off") || !strcasecmp(val, "0") ||
            !strcasecmp(val, "false") || !strcasecmp(val, "no")) continue;
        int fam = !strcasecmp(names[i], want[0]) ? 2 :
                  !strcasecmp(names[i], want[1]) ? 3 :
                  (want[0][0] || want[1][0]) ? 0 : mod_family(names[i]);
        if (fam) {
            if (chosen < 0) chosen = nnpad_button_prompts();
            if (fam == chosen && !prompt[0]) snprintf(prompt, sizeof prompt, "%s", romfs);
            continue;
        }
        if (nroots < 64) snprintf(roots[nroots++], MAX_PATH, "%s", romfs);
    }
    if (prompt[0]) {
        const char *e = getenv("WT_PROMPT_SWAP");
        snprintf(g_rom_mod[g_rom_mods++], MAX_PATH, "%s", prompt);
        snprintf(g_prompt_root, sizeof g_prompt_root, "%s/", prompt);
        g_prompt_swap = (e && e[0]) ? (atoi(e) != 0) : nnpad_prompts_by_letter();
        if (g_prompt_swap) prompt_places_by_letter();
    }
    for (int i = nroots - 1; i >= 0 && g_rom_mods < ROM_MOD_MAX; i--) {
        snprintf(g_rom_mod[g_rom_mods++], MAX_PATH, "%s", roots[i]);
    }
    pkz_views_build(dir);
    for (int i = 0; i < n; i++) free(names[i]);
    free(ini);
}

/* ---- tombstones ---- */
static int tomb_find(Mount *m, const char *rel) {
    for (int i = 0; i < m->tomb_n; i++) {
        if (!strcasecmp(m->tomb[i], rel)) return i;
    }
    return -1;
}

static int tomb_hides(Mount *m, const char *rel) {
    for (int i = 0; i < m->tomb_n; i++) {
        size_t n = strlen(m->tomb[i]);
        if (!strncasecmp(m->tomb[i], rel, n) && (rel[n] == 0 || rel[n] == '/' || rel[n] == '\\')) return 1;
    }
    return 0;
}

static void tomb_add(Mount *m, const char *rel) {
    if (tomb_find(m, rel) >= 0) return;
    m->tomb = realloc(m->tomb, sizeof(char *) * (size_t)(m->tomb_n + 1));
    m->tomb[m->tomb_n++] = strdup(rel);
}

void tomb_clear(Mount *m) {
    for (int i = 0; i < m->tomb_n; i++) free(m->tomb[i]);
    free(m->tomb);
    m->tomb = NULL;
    m->tomb_n = 0;
}

/* ---- path resolution ---- */
Mount *mount_find(const char *name, size_t n) {
    for (int i = 0; i < MOUNT_MAX; i++) {
        if (g_mounts[i].kind && strlen(g_mounts[i].name) == n && !strncmp(g_mounts[i].name, name, n)) {
            return &g_mounts[i];
        }
    }
    return NULL;
}

uint32_t split_path(const char *guest, Mount **mount, char *rel) {
    const char *colon = guest ? strchr(guest, ':') : NULL;
    if (!colon) return RESULT_NOT_MOUNTED;
    fs_roots();
    Mount *m = mount_find(guest, (size_t)(colon - guest));
    if (!m) return RESULT_NOT_MOUNTED;
    const char *rest = colon + 1;
    while (*rest == '/' || *rest == '\\') rest++;
    snprintf(rel, MAX_PATH, "%s", rest);
    for (char *p = rel; *p; p++) if (*p == '\\') *p = '/';
    size_t len = strlen(rel);
    while (len > 0 && rel[len - 1] == '/') rel[--len] = 0;
    *mount = m;
    return 0;
}

int view_path(Mount *m, const char *rel, char *out) {
    if (m->kind == MK_ROM) {
        for (int i = 0; i < g_rom_mods; i++) {
            join(out, g_rom_mod[i], rel);
            if (exists(out)) return 1;
        }
    }
    if (m->work[0]) {
        if (tomb_hides(m, rel)) {
            join(out, m->work, rel);
            return exists(out);
        }
        join(out, m->work, rel);
        if (exists(out)) return 1;
    }
    join(out, m->root, rel);
    return exists(out);
}

int fs_rom_mod_serves(const char *rel, const char *mod) {
    char out[MAX_PATH];
    fs_roots();
    PkzView *v = pkz_view_for(rel);
    for (int k = 0; v && k < v->nparts; k++) {
        if (strstr(v->part[k].path, mod)) return 1;
    }
    if (v) return 0;
    for (int i = 0; i < g_rom_mods; i++) {
        join(out, g_rom_mod[i], rel);
        if (exists(out)) return strstr(g_rom_mod[i], mod) != NULL;
    }
    return 0;
}

int fs_rom_hidden(const char *guest_dir, const char *name) {
    Mount *m;
    char rel[MAX_PATH];
    fs_lock();
    int r = !split_path(guest_dir, &m, rel) && m->kind == MK_ROM && !rel[0] && pkz_top(name);
    fs_unlock();
    return r;
}

static int view_parent_is_dir(Mount *m, const char *rel) {
    char parent[MAX_PATH], host[MAX_PATH];
    snprintf(parent, sizeof parent, "%s", rel);
    char *s = strrchr(parent, '/');
    if (!s) return 1;
    *s = 0;
    return view_path(m, parent, host) && is_dir(host);
}

int fs_dir_roots(const char *guest, char roots[][MAX_PATH], uint32_t *result) {
    Mount *m;
    char rel[MAX_PATH], host[MAX_PATH];
    int n = 0;
    fs_lock();
    *result = split_path(guest, &m, rel);
    if (!*result) {
        if (!view_path(m, rel, host) || !is_dir(host)) {
            *result = RESULT_PATH_NOT_FOUND;
        } else {
            if (m->kind == MK_ROM) {
                for (int i = 0; i < g_rom_mods; i++) {
                    join(roots[n], g_rom_mod[i], rel);
                    if (is_dir(roots[n])) n++;
                }
            }
            if (m->work[0]) {
                join(roots[n], m->work, rel);
                if (is_dir(roots[n])) n++;
            }
            if (!m->work[0] || !tomb_hides(m, rel)) {
                join(roots[n], m->root, rel);
                if (is_dir(roots[n])) n++;
            }
        }
    }
    fs_unlock();
    return n;
}

int fs_dir_hidden(const char *guest_dir, const char *name) {
    Mount *m;
    char rel[MAX_PATH], full[MAX_PATH];
    int hidden = 0;
    fs_lock();
    if (!split_path(guest_dir, &m, rel) && m->work[0]) {
        join(full, rel, name);
        hidden = tomb_hides(m, rel[0] ? full : name);
    }
    fs_unlock();
    return hidden;
}

uint32_t fs_delete_directory(const char *guest) {
    Mount *m;
    char rel[MAX_PATH], host[MAX_PATH], roots[FS_DIR_ROOTS][MAX_PATH];
    uint32_t r;
    fs_lock();
    r = split_path(guest, &m, rel);
    if (!r && m->kind == MK_ROM) r = RESULT_PERMISSION_DENIED;
    if (!r && (!view_path(m, rel, host) || !is_dir(host))) r = RESULT_PATH_NOT_FOUND;
    fs_unlock();
    if (r) return r;

    uint32_t r2;
    int n = fs_dir_roots(guest, roots, &r2);
    for (int i = 0; i < n; i++) {
        DIR *d = opendir(roots[i]);
        if (!d) continue;
        struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            int from_committed = !m->work[0] || strncasecmp(roots[i], m->work, strlen(m->work)) != 0;
            if (from_committed && m->work[0] && fs_dir_hidden(guest, de->d_name)) continue;
            closedir(d);
            return RESULT_DIRECTORY_NOT_EMPTY;
        }
        closedir(d);
    }
    fs_lock();
    if (m->work[0]) {
        char w[MAX_PATH], cm[MAX_PATH];
        join(w, m->work, rel);
        join(cm, m->root, rel);
        if (is_dir(w)) os_dir_delete(w);
        if (is_dir(cm)) tomb_add(m, rel);
    } else {
        r = (os_dir_delete(host) == 0) ? 0 : RESULT_GENERIC_FAILURE;
    }
    fs_unlock();
    return r;
}
