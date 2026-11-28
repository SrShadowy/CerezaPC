/* CerezaPC - nn::fs PKZ Layered Archive Subsystem
 * Linux First: Pure POSIX, zero <windows.h> leakage.
 * Budget: <= 450 lines. */
#include "nnfs_internal.h"

typedef struct { char rel[64]; PkzEnt *ent; int n; uint64_t fsize; char *blob; } PkzArc;
typedef struct { intptr_t h; int n; uint64_t off[8]; uint8_t val[8][20]; } PromptSwap;

static PkzView *g_pkz_view;
static int g_pkz_views;
static PkzArc *g_pkz_arc;
static int g_pkz_arcs;
static char **g_pkz_top;
static int g_pkz_tops, g_pkz_new_bytes;

static PromptSwap g_pswap[16];
static pthread_rwlock_t g_pswap_lock = PTHREAD_RWLOCK_INITIALIZER;
static PkzOpen g_pkz_open[256];
static pthread_rwlock_t g_pkz_lock = PTHREAD_RWLOCK_INITIALIZER;

static int pkz_table(const char *path, PkzEnt **ent, int *n, uint64_t *fsize, char **blob) {
    uint8_t h[0x20];
    uint32_t count = 0, toff = 0, nsize = 0;
    char *t = NULL;
    PkzEnt *e = NULL;
    int ok = 0;
    int64_t sz = os_file_path_size(path);
    FILE *f = fopen(path, "rb");
    if (f && sz > 0 && fread(h, 1, 0x20, f) == 0x20 && !memcmp(h, "pkzl", 4) &&
        h[4] == 0 && h[5] == 0 && h[6] == 2 && h[7] == 0) {
        memcpy(&count, h + 0x10, 4);
        memcpy(&toff, h + 0x14, 4);
        memcpy(&nsize, h + 0x18, 4);
        size_t tl = (size_t)count * 0x20 + nsize;
        *fsize = (uint64_t)sz;
        if (count && count < 100000 && nsize < (16u << 20) && toff < 0x7fffffff &&
            (t = malloc(tl + 1)) && (e = malloc(sizeof *e * count)) &&
            !fseek(f, (long)toff, SEEK_SET) && fread(t, 1, tl, f) == tl) {
            const char *names = t + (size_t)count * 0x20;
            t[tl] = 0;
            ok = 1;
            for (uint32_t i = 0; i < count && ok; i++) {
                uint32_t no, co;
                memcpy(&no, t + i * 0x20, 4);
                memcpy(&co, t + i * 0x20 + 4, 4);
                e[i].name = names + (no < nsize ? no : nsize);
                e[i].codec = names + (co < nsize ? co : nsize);
                e[i].part = 0;
                memcpy(&e[i].size, t + i * 0x20 + 8, 8);
                memcpy(&e[i].off, t + i * 0x20 + 0x10, 8);
                memcpy(&e[i].csize, t + i * 0x20 + 0x18, 8);
                ok = e[i].name[0] && e[i].codec[0] &&
                     e[i].off + e[i].csize >= e[i].off &&
                     e[i].off + e[i].csize <= *fsize;
            }
        }
    }
    if (f) fclose(f);
    if (!ok) { free(t); free(e); return 0; }
    *ent = e; *n = (int)count; *blob = t;
    return 1;
}

int pkz_top(const char *name) {
    for (int i = 0; i < g_pkz_tops; i++) {
        if (!strcasecmp(g_pkz_top[i], name)) return 1;
    }
    return 0;
}

static void pkz_top_add(const char *name, size_t n) {
    char tmp[MAX_PATH];
    snprintf(tmp, sizeof tmp, "%.*s", (int)n, name);
    if (pkz_top(tmp)) return;
    g_pkz_top = realloc(g_pkz_top, sizeof *g_pkz_top * (size_t)(g_pkz_tops + 1));
    g_pkz_top[g_pkz_tops++] = strdup(tmp);
}

static void pkz_index(void) {
    for (int i = 0; i < g_pkz_views; i++) {
        for (int k = 0; k < g_pkz_view[i].nparts; k++) free(g_pkz_view[i].part[k].path);
        free(g_pkz_view[i].part);
        free(g_pkz_view[i].head);
    }
    for (int i = 0; i < g_pkz_tops; i++) free(g_pkz_top[i]);
    g_pkz_views = g_pkz_tops = g_pkz_arcs = g_pkz_new_bytes = 0;

    DIR *d = opendir(g_rom_root);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d))) {
        size_t l = strlen(de->d_name);
        if (l < 5 || strcasecmp(de->d_name + l - 4, ".pkz") != 0) continue;
        PkzArc a;
        if (l >= sizeof a.rel) continue;
        snprintf(a.rel, sizeof a.rel, "%s", de->d_name);
        char path[MAX_PATH];
        join(path, g_rom_root, a.rel);
        if (!pkz_table(path, &a.ent, &a.n, &a.fsize, &a.blob)) continue;
        pkz_top_add(a.rel, l - 4);
        for (int i = 0; i < a.n; i++) {
            pkz_top_add(a.ent[i].name, strcspn(a.ent[i].name, "/"));
        }
        g_pkz_arc = realloc(g_pkz_arc, sizeof *g_pkz_arc * (size_t)(g_pkz_arcs + 1));
        g_pkz_arc[g_pkz_arcs++] = a;
    }
    closedir(d);
}

static PkzEnt *g_pe;
static int g_pn, g_pbase, *g_pidx;

static int pe_cmp(const void *a, const void *b) {
    return strcasecmp(g_pe[*(const int *)a].name, g_pe[*(const int *)b].name);
}

static int pe_find(const char *name) {
    for (int lo = 0, hi = g_pbase - 1; lo <= hi; ) {
        int mid = (lo + hi) / 2;
        int c = strcasecmp(name, g_pe[g_pidx[mid]].name);
        if (!c) return g_pidx[mid];
        if (c < 0) hi = mid - 1; else lo = mid + 1;
    }
    for (int k = g_pbase; k < g_pn; k++) {
        if (!strcasecmp(name, g_pe[k].name)) return k;
    }
    return -1;
}

static void pe_put(PkzEnt e, int *repl, int *added) {
    int k = pe_find(e.name);
    if (k < 0) {
        const char *leaf = strrchr(e.name, '/');
        g_pe = realloc(g_pe, sizeof *g_pe * (size_t)(g_pn + 1));
        k = g_pn++;
        (*added)++;
        g_pkz_new_bytes += (int)strlen(leaf ? leaf + 1 : e.name) + 1;
    } else {
        if (k < g_pbase && g_pe[k].part == 0) (*repl)++;
        e.name = g_pe[k].name;
    }
    g_pe[k] = e;
}

static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void put64(uint8_t *p, uint64_t v) { memcpy(p, &v, 8); }

void pkz_views_build(const char *dir) {
    (void)dir;
    pkz_index();
}

PkzView *pkz_view_for(const char *rel) {
    for (int i = 0; i < g_pkz_views; i++) {
        if (!strcasecmp(g_pkz_view[i].rel, rel)) return &g_pkz_view[i];
    }
    return NULL;
}

static int read_some(intptr_t h, uint64_t off, void *buf, size_t n) {
    return os_file_pread(h, buf, n, (int64_t)off) == (int64_t)n;
}

void prompt_swap_open(intptr_t h, const char *path) {
    size_t lr = strlen(g_prompt_root), lp = strlen(path);
    if (!g_prompt_swap || lp < 4 || strncasecmp(path, g_prompt_root, lr) || strcasecmp(path + lp - 4, ".dat")) return;
    uint32_t hd[7];
    if (!read_some(h, 0, hd, sizeof hd) || memcmp(hd, "DAT", 4) || !hd[1] || hd[1] > 4096) return;
    uint32_t n = hd[1], *offs = calloc(n, 4), *sizes = calloc(n, 4);
    char *ext = calloc(n, 4);
    PromptSwap ps;
    memset(&ps, 0, sizeof ps); ps.h = h;
    if (offs && sizes && ext && read_some(h, hd[2], offs, 4 * n) && read_some(h, hd[3], ext, 4 * n) && read_some(h, hd[5], sizes, 4 * n)) {
        for (uint32_t i = 0; i < n; i++) {
            uint32_t u[4];
            if (memcmp(ext + 4 * i, "uvd", 4) || sizes[i] < 16 || !read_some(h, offs[i], u, sizeof u)) continue;
            if (!u[1] || u[1] > 65536 || (uint64_t)u[2] + 96ull * u[1] > sizes[i]) continue;
            uint8_t *rec = malloc(96 * (size_t)u[1]);
            int at[5] = {-1, -1, -1, -1, -1};
            if (rec && read_some(h, (uint64_t)offs[i] + u[2], rec, 96 * u[1])) {
                for (uint32_t k = 0; k < u[1]; k++) {
                    const char *nm = (const char *)rec + 96 * k;
                    if (!memcmp(nm, "btn_00", 6) && nm[6] >= '1' && nm[6] <= '4' && !nm[7]) at[nm[6] - '0'] = (int)k;
                }
                for (int p = 1; p <= 3; p += 2) {
                    if (at[p] < 0 || at[p + 1] < 0 || ps.n + 2 > 8) continue;
                    for (int s = 0; s < 2; s++) {
                        ps.off[ps.n] = (uint64_t)offs[i] + u[2] + 96ull * (uint64_t)at[p + s] + 68;
                        memcpy(ps.val[ps.n], rec + 96 * (size_t)at[p + 1 - s] + 68, 20);
                        ps.n++;
                    }
                }
            }
            free(rec);
        }
    }
    free(offs); free(sizes); free(ext);
    if (!ps.n) return;
    pthread_rwlock_wrlock(&g_pswap_lock);
    for (int i = 0; i < 16; i++) if (!g_pswap[i].h) { g_pswap[i] = ps; break; }
    pthread_rwlock_unlock(&g_pswap_lock);
    printf("romfs mods: %s: pictures of A/B and X/Y exchanged\n", path + lr);
}

void prompt_swap_read(intptr_t h, uint64_t off, uint8_t *buf, uint64_t got) {
    if (!g_prompt_swap) return;
    pthread_rwlock_rdlock(&g_pswap_lock);
    for (int i = 0; i < 16; i++) {
        if (g_pswap[i].h != h) continue;
        for (int k = 0; k < g_pswap[i].n; k++) {
            uint64_t a = g_pswap[i].off[k], b = a + 20;
            uint64_t lo = a > off ? a : off, hi = b < off + got ? b : off + got;
            if (lo < hi) memcpy(buf + (lo - off), g_pswap[i].val[k] + (lo - a), (size_t)(hi - lo));
        }
        break;
    }
    pthread_rwlock_unlock(&g_pswap_lock);
}

void prompt_swap_close(intptr_t h) {
    if (!g_prompt_swap) return;
    pthread_rwlock_wrlock(&g_pswap_lock);
    for (int i = 0; i < 16; i++) {
        if (g_pswap[i].h == h) memset(&g_pswap[i], 0, sizeof g_pswap[i]);
    }
    pthread_rwlock_unlock(&g_pswap_lock);
}

uint64_t read_host(intptr_t h, uint64_t pos, void *buf, uint64_t size) {
    uint64_t total = 0;
    while (total < size) {
        size_t chunk = (size - total > 0x40000000) ? 0x40000000 : (size_t)(size - total);
        int64_t got = os_file_pread(h, (char *)buf + total, chunk, (int64_t)(pos + total));
        if (got <= 0) break;
        total += (uint64_t)got;
    }
    return total;
}

int pkz_open_add(intptr_t h, PkzView *v) {
    int ok = 0;
    pthread_rwlock_wrlock(&g_pkz_lock);
    for (int i = 0; i < 256 && !ok; i++) {
        if (!g_pkz_open[i].h) {
            g_pkz_open[i] = (PkzOpen){h, v, OS_INVALID_FILE, 0};
            ok = 1;
        }
    }
    pthread_rwlock_unlock(&g_pkz_lock);
    return ok;
}

PkzOpen *pkz_open_of(intptr_t h) {
    PkzOpen *o = NULL;
    if (!g_pkz_views) return NULL;
    pthread_rwlock_rdlock(&g_pkz_lock);
    for (int i = 0; i < 256 && !o; i++) {
        if (g_pkz_open[i].h == h) o = &g_pkz_open[i];
    }
    pthread_rwlock_unlock(&g_pkz_lock);
    return o;
}

void pkz_open_close(intptr_t h) {
    PkzOpen *o = pkz_open_of(h);
    if (!o) return;
    pthread_rwlock_wrlock(&g_pkz_lock);
    if (o->src != OS_INVALID_FILE) os_file_close(o->src);
    memset(o, 0, sizeof *o);
    pthread_rwlock_unlock(&g_pkz_lock);
}

uint64_t pkz_view_read(PkzOpen *o, uint64_t off, uint8_t *buf, uint64_t size) {
    PkzView *v = o->v;
    uint64_t total = 0;
    while (total < size && off + total < v->vsize) {
        uint64_t at = off + total, n = size - total;
        if (at < v->head_len) {
            if (n > v->head_len - at) n = v->head_len - at;
            memcpy(buf + total, v->head + at, (size_t)n);
            total += n;
            continue;
        }
        int k = -1;
        for (int lo = 0, hi = v->nparts - 1; lo <= hi; ) {
            int mid = (lo + hi) / 2;
            if (v->part[mid].voff <= at) { k = mid; lo = mid + 1; }
            else hi = mid - 1;
        }
        if (k < 0 || at >= v->part[k].voff + v->part[k].size) {
            uint64_t end = k + 1 < v->nparts ? v->part[k + 1].voff : v->vsize;
            if (n > end - at) n = end - at;
            memset(buf + total, 0, (size_t)n);
            total += n;
            continue;
        }
        PkzPart *p = &v->part[k];
        intptr_t s = o->h;
        if (n > p->voff + p->size - at) n = p->voff + p->size - at;
        if (k) {
            pthread_rwlock_wrlock(&g_pkz_lock);
            s = (o->src != OS_INVALID_FILE && o->src_part == k) ? o->src : OS_INVALID_FILE;
            if (s != OS_INVALID_FILE) o->src = OS_INVALID_FILE;
            pthread_rwlock_unlock(&g_pkz_lock);
            if (s == OS_INVALID_FILE) s = os_file_open(p->path, OS_FILE_READ);
            if (s == OS_INVALID_FILE) break;
        }
        uint64_t got = read_host(s, at - p->voff, buf + total, n);
        if (k) {
            intptr_t old = OS_INVALID_FILE;
            pthread_rwlock_wrlock(&g_pkz_lock);
            old = o->src;
            o->src = s;
            o->src_part = k;
            pthread_rwlock_unlock(&g_pkz_lock);
            if (old != OS_INVALID_FILE) os_file_close(old);
        }
        total += got;
        if (got != n) break;
    }
    return total;
}
