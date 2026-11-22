/* CerezaPC nn::movie types: MediaData, Buffer and Memory helpers
 * Linux First: Pure POSIX, zero <windows.h> leakage.
 * Budget: <= 350 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nnmovie_internal.h"

int g_movie_log;
uint64_t g_movie_alloc_fn, g_movie_free_fn, g_movie_alloc_user;

void hs_free(Sample *s) {
    if (s) {
        free(s->data);
        free(s);
    }
}

uint64_t gcall(Ctx *c, uint64_t fn, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    uint64_t save[9], lr = c->x[30], f = c->fn;
    memcpy(save, c->x, sizeof(save));
    c->x[0] = a0;
    c->x[1] = a1;
    c->x[2] = a2;
    c->x[3] = a3;
    c->x[4] = a4;
    call_guest(c, fn);
    uint64_t r = c->x[0];
    memcpy(c->x, save, sizeof(save));
    c->x[30] = lr;
    c->fn = f;
    return r;
}

void gfree(Ctx *c, void *p, int owns) {
    if (!p) return;
    if (owns == 1 && g_movie_free_fn) {
        gcall(c, g_movie_free_fn, (uint64_t)(uintptr_t)p, g_movie_alloc_user, 0, 0, 0);
    } else if (owns == 2) {
        free(p);
    }
}

/* ---------------------------------------------------------------- movie::MediaData */
enum {
    MD_NONE, MD_I32, MD_I64, MD_F32, MD_F64,
    MD_STR, MD_PTR, MD_SIZE, MD_RECT, MD_BUF
};

typedef struct {
    char key[40];
    int type;
    int32_t i32;
    int64_t i64;
    float f32;
    double f64;
    char *str;
    uint64_t ptr;
    int rect[4];
} MDEntry;

typedef struct MD {
    int n;
    MDEntry e[40];
} MD;

MD *md_of(uint64_t guest) {
    return guest ? (MD *)(uintptr_t)rd64(guest) : NULL;
}

static MDEntry *md_find(MD *m, const char *key) {
    if (!m) return NULL;
    for (int i = 0; i < m->n; i++) {
        if (strcmp(m->e[i].key, key) == 0) return &m->e[i];
    }
    return NULL;
}

static MDEntry *md_put(MD *m, const char *key, int type) {
    MDEntry *e = md_find(m, key);
    if (!e) {
        if (m->n >= (int)(sizeof(m->e) / sizeof(m->e[0]))) return NULL;
        e = &m->e[m->n++];
        memset(e, 0, sizeof(*e));
        strncpy(e->key, key, sizeof(e->key) - 1);
    } else if (e->str) {
        free(e->str);
        e->str = NULL;
    }
    e->type = type;
    return e;
}

void md_set_i32(MD *m, const char *k, int32_t v) {
    MDEntry *e = md_put(m, k, MD_I32);
    if (e) e->i32 = v;
}

void md_set_i64(MD *m, const char *k, int64_t v) {
    MDEntry *e = md_put(m, k, MD_I64);
    if (e) e->i64 = v;
}

void md_set_str(MD *m, const char *k, const char *v) {
    MDEntry *e = md_put(m, k, MD_STR);
    if (e) e->str = strdup(v ? v : "");
}

void md_set_ptr(MD *m, const char *k, uint64_t v) {
    MDEntry *e = md_put(m, k, MD_PTR);
    if (e) e->ptr = v;
}

void md_clear(MD *m) {
    if (!m) return;
    for (int i = 0; i < m->n; i++) free(m->e[i].str);
    m->n = 0;
}

int md_get_i32(MD *m, const char *k, int32_t *out) {
    MDEntry *e = md_find(m, k);
    if (!e) return 0;
    if (e->type == MD_I32) *out = e->i32;
    else if (e->type == MD_I64 || e->type == MD_SIZE) *out = (int32_t)e->i64;
    else return 0;
    return 1;
}

int md_get_i64(MD *m, const char *k, int64_t *out) {
    MDEntry *e = md_find(m, k);
    if (!e) return 0;
    if (e->type == MD_I64 || e->type == MD_SIZE) *out = e->i64;
    else if (e->type == MD_I32) *out = e->i32;
    else return 0;
    return 1;
}

int md_get_str(MD *m, const char *k, const char **out) {
    MDEntry *e = md_find(m, k);
    if (!e || e->type != MD_STR) return 0;
    *out = e->str;
    return 1;
}

int md_get_ptr(MD *m, const char *k, uint64_t *out) {
    MDEntry *e = md_find(m, k);
    if (!e || e->type != MD_PTR) return 0;
    *out = e->ptr;
    return 1;
}

void mdata_ctor(Ctx *c) {
    MD *m = (MD *)calloc(1, sizeof(*m));
    wr64(A0, (uint64_t)(uintptr_t)m);
}

void mdata_dtor(Ctx *c) {
    MD *m = md_of(A0);
    if (m) {
        md_clear(m);
        free(m);
        wr64(A0, 0);
    }
}

void mdata_Clear(Ctx *c) {
    md_clear(md_of(A0));
}

void mdata_FindInt32(Ctx *c) {
    int32_t v = 0;
    int ok = md_get_i32(md_of(A0), (const char *)(uintptr_t)A1, &v);
    if (ok && A2) wr32(A2, (uint32_t)v);
    RET(ok);
}

void mdata_FindInt64(Ctx *c) {
    int64_t v = 0;
    int ok = md_get_i64(md_of(A0), (const char *)(uintptr_t)A1, &v);
    if (ok && A2) wr64(A2, (uint64_t)v);
    RET(ok);
}

void mdata_FindString(Ctx *c) {
    const char *s = NULL;
    int ok = md_get_str(md_of(A0), (const char *)(uintptr_t)A1, &s);
    if (ok && A2) wr64(A2, (uint64_t)(uintptr_t)s);
    RET(ok);
}

/* ---------------------------------------------------------------- movie::Buffer */
static void buf_zero(uint64_t b) {
    memset((void *)(uintptr_t)b, 0, 0x40);
}

void buf_ctor(Ctx *c) {
    buf_zero(A0);
}

void buf_ctor_data(Ctx *c) {
    uint64_t b = A0;
    buf_zero(b);
    wr64(b + B_BASE, A1);
    wr64(b + B_CAP, A2);
}

void buf_release(Ctx *c, uint64_t b) {
    uint8_t owns = rd8(b + B_OWNS);
    if (owns) gfree(c, (void *)(uintptr_t)rd64(b + B_BASE), owns);
    wr64(b + B_BASE, 0);
    wr8(b + B_OWNS, 0);
}

void buf_dtor(Ctx *c) {
    buf_release(c, A0);
}

void buf_SetRange(Ctx *c) {
    wr32(A0 + B_OFFSET, (uint32_t)A1);
    wr32(A0 + B_SIZE, (uint32_t)A2);
}

void buf_Size(Ctx *c) {
    RET(rd32(A0 + B_SIZE));
}

void buf_Offset(Ctx *c) {
    RET(rd32(A0 + B_OFFSET));
}
