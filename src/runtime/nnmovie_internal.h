/* CerezaPC nn::movie internal subsystem contract
 * Linux First: Pure POSIX / FFmpeg, zero <windows.h> leakage.
 * Budget: <= 120 lines. */
#ifndef CEREZA_NNMOVIE_INTERNAL_H
#define CEREZA_NNMOVIE_INTERNAL_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime.h"
#include "hostrt.h"
#include "os_sync.h"
#include "image_layout.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define A4 (c->x[4])
#define RET(v) (c->x[0] = (uint64_t)(v))

enum {
    ST_OK = 0, ST_FAILED = 0x1000, ST_UNSUPPORTED = 0x1006, ST_INVALID = 0x100b,
    ST_NO_OUTPUT = 0x100e, ST_NO_INPUT = 0x1011, ST_END = 0x2000, FLAG_EOS = 4
};

#define MAX_TRACKS 8
#define SLOT_BYTES 64
#define TOKEN_MAGIC 0x4d4f564945544f4bULL
#define GAME_DELETE (GUEST_BASE + GAME_OPDELETE_OFF)

enum { B_OFFSET = 0x00, B_SIZE = 0x04, B_U32 = 0x0c, B_OWNS = 0x10, B_CAP = 0x18, B_I64 = 0x20, B_BASE = 0x28 };

typedef struct Sample { unsigned char *data; size_t len; } Sample;
typedef struct { uint64_t magic; Sample *s; int64_t ts; uint64_t gen; } Token;
typedef struct { int kind, w, h, rate, ch, selected, eos, failed; char mime[48]; double fps; } Track;

struct AvSrc;
typedef struct Ext {
    os_mutex_t cs;
    struct AvSrc *rd;
    int ntracks;
    Track tr[MAX_TRACKS];
    int64_t duration_us;
    int have_pending, pend_track, pend_consumed, eos;
    Sample *pending;
    int64_t pend_us;
    struct { int have; Sample *s; int64_t us; } ahead[MAX_TRACKS];
    char path[260];
    unsigned long long samples_read;
    volatile uint64_t gen;
} Ext;

typedef struct Dec Dec;
struct MD;

/* Memory & Object Helpers (nnmovie_types.c) */
void     hs_free(Sample *s);
uint64_t gcall(Ctx *c, uint64_t fn, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4);
void     gfree(Ctx *c, void *p, int owns);
struct MD *md_of(uint64_t guest);
void     md_clear(struct MD *m);
void     md_set_i32(struct MD *m, const char *k, int32_t v);
void     md_set_i64(struct MD *m, const char *k, int64_t v);
void     md_set_str(struct MD *m, const char *k, const char *v);
void     md_set_ptr(struct MD *m, const char *k, uint64_t v);
int      md_get_i32(struct MD *m, const char *k, int32_t *out);
int      md_get_i64(struct MD *m, const char *k, int64_t *out);
int      md_get_str(struct MD *m, const char *k, const char **out);
int      md_get_ptr(struct MD *m, const char *k, uint64_t *out);
void     buf_release(Ctx *c, uint64_t b);

/* FFmpeg Demux & Decode Engine (nnmovie_ffmpeg.c) */
int  ext_open_bytes(Ext *e, unsigned char *data, size_t size);
int  ext_select(Ext *e, int i, int on);
int  src_read(Ext *e, int i, Sample **out, int64_t *us);
int  src_seek(Ext *e, int64_t us);
void src_close(Ext *e);
int  ext_fill(Ext *e);
void ext_lock(Ext *e);
void ext_unlock(Ext *e);
void release_pending(Ext *e);
void release_ahead(Ext *e, int track);

/* Decoder Subsystem (nnmovie_decoder.c) */
Dec *dec_create(int type, int fmt, int mode, int n, uint64_t vtable);
void dec_dtor(Ctx *c);
void dec_deleting_dtor(Ctx *c);
void dec_Configure(Ctx *c);
void dec_RegisterClientEvents(Ctx *c);
void dec_GetOutputFormat(Ctx *c);
void dec_GetOutputBufferFormat(Ctx *c);
void dec_Start(Ctx *c);
void dec_Stop(Ctx *c);
void dec_Reset(Ctx *c);
void dec_Flush(Ctx *c);
void dec_GetLastError(Ctx *c);
void dec_AcquireInputBufferIndex(Ctx *c);
void dec_GetInputBuffer(Ctx *c);
void dec_SendInputBufferForDecode(Ctx *c);
void dec_AcquireOutputBufferIndex(Ctx *c);
void dec_GetOutputBuffer(Ctx *c);
void dec_GetOutputBufferWithFormat(Ctx *c);
void dec_GetOutputBufferSize(Ctx *c);
void dec_ReleaseOutputBufferIndex(Ctx *c);

/* Logging & Config */
extern int g_movie_log;
extern uint64_t g_movie_alloc_fn, g_movie_free_fn, g_movie_alloc_user;

#endif /* CEREZA_NNMOVIE_INTERNAL_H */
