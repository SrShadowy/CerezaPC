/* CerezaPC nn::movie extractor subsystem
 * Linux First: Pure POSIX / FFmpeg video stream extraction, zero <windows.h> leakage.
 * Budget: <= 350 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "runtime.h"
#include "hostrt.h"
#include "os_sync.h"
#include "nnmovie_internal.h"

static inline Ext *ext_of(uint64_t guest) {
    return guest ? (Ext *)(uintptr_t)rd64(guest + 8) : NULL;
}

static void ext_dtor_common(Ctx *c, int deleting) {
    Ext *e = ext_of(A0);
    if (e) {
        ext_lock(e);
        release_pending(e);
        release_ahead(e, -1);
        src_close(e);
        ext_unlock(e);
        os_mutex_destroy(&e->cs);
        printf("movie: Extractor destroyed (%llu samples read)\n", e->samples_read);
        free(e);
        wr64(A0 + 8, 0);
    }
    if (deleting) {
        gcall(c, GAME_DELETE, A0, 0, 0, 0, 0);
    }
}

void ext_dtor(Ctx *c) {
    ext_dtor_common(c, 0);
}

void ext_deleting_dtor(Ctx *c) {
    ext_dtor_common(c, 1);
}

static int ext_set_source_bytes(Ext *e, unsigned char *data, size_t size) {
    const char *save = getenv("WT_MOVIE_SAVE");
    if (save) {
        FILE *f = fopen(save, "wb");
        if (f) {
            fwrite(data, 1, size, f);
            fclose(f);
            printf("movie: saved %zu bytes to %s\n", size, save);
        }
    }
    int ok = ext_open_bytes(e, data, size);
    return ok ? ST_OK : ST_FAILED;
}

void ext_SetDataSource_reader(Ctx *c) {
    Ext *e = ext_of(A0);
    uint64_t reader = A1;
    const char *path = (const char *)(uintptr_t)A2;
    if (!e || !reader) {
        RET(ST_INVALID);
        return;
    }
    strncpy(e->path, path ? path : "", sizeof(e->path) - 1);
    uint64_t vt = rd64(reader);
    uint64_t handle = 0;
    uint64_t ok = gcall(c, rd64(vt + 0x10), reader, (uint64_t)(uintptr_t)path, (uint64_t)(uintptr_t)&handle, 0, 0);
    if (!(ok & 1)) {
        printf("movie: SetDataSource(%s): the game's reader could not open it\n", path);
        RET(ST_FAILED);
        return;
    }
    int64_t size = 0;
    uint64_t r = gcall(c, rd64(vt + 0x28), reader, handle, (uint64_t)(uintptr_t)&size, 0, 0);
    if (size <= 0 || size > (int64_t)2 << 30) {
        printf("movie: SetDataSource(%s): GetSize -> %llx, size %lld\n", path, (unsigned long long)r, (long long)size);
        gcall(c, rd64(vt + 0x20), reader, handle, 0, 0, 0);
        RET(ST_FAILED);
        return;
    }
    unsigned char *data = malloc((size_t)size);
    if (!data) {
        gcall(c, rd64(vt + 0x20), reader, handle, 0, 0, 0);
        RET(ST_FAILED);
        return;
    }
    int64_t got = 0;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    while (got < size) {
        uint64_t chunk = (uint64_t)(size - got) < (8u << 20) ? (uint64_t)(size - got) : (8u << 20);
        int64_t n = (int64_t)gcall(c, rd64(vt + 0x18), reader, handle, (uint64_t)got, (uint64_t)(uintptr_t)(data + got), chunk);
        if (n <= 0) break;
        got += n;
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    gcall(c, rd64(vt + 0x20), reader, handle, 0, 0, 0);
    double elapsed = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) * 1e-9;
    printf("movie: SetDataSource(%s): read %lld of %lld bytes in %.2f s\n", path, (long long)got, (long long)size, elapsed);
    if (got != size) {
        free(data);
        RET(ST_FAILED);
        return;
    }
    RET(ext_set_source_bytes(e, data, (size_t)size));
}

void ext_SetDataSource_path(Ctx *c) {
    Ext *e = ext_of(A0);
    const char *path = (const char *)(uintptr_t)A1;
    if (!e || !path) {
        RET(ST_INVALID);
        return;
    }
    strncpy(e->path, path, sizeof(e->path) - 1);
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("movie: SetDataSource(%s): not a host file\n", path);
        RET(ST_FAILED);
        return;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *data = malloc((size_t)sz);
    size_t got = fread(data, 1, (size_t)sz, f);
    fclose(f);
    RET(got == (size_t)sz ? ext_set_source_bytes(e, data, got) : ST_FAILED);
}

void ext_SetDataSource_mem(Ctx *c) {
    Ext *e = ext_of(A0);
    if (!e || !A1 || (int)A2 <= 0) {
        RET(ST_INVALID);
        return;
    }
    strcpy(e->path, "memory.webm");
    unsigned char *data = malloc((size_t)(int)A2);
    memcpy(data, (void *)(uintptr_t)A1, (size_t)(int)A2);
    RET(ext_set_source_bytes(e, data, (size_t)(int)A2));
}

void ext_GetTrackCount(Ctx *c) {
    Ext *e = ext_of(A0);
    if (!e || !A1) {
        RET(ST_INVALID);
        return;
    }
    wr32(A1, (uint32_t)(e->rd ? e->ntracks : 0));
    RET(e->rd ? ST_OK : ST_FAILED);
}

void ext_GetTrackConfiguration(Ctx *c) {
    Ext *e = ext_of(A0);
    int i = (int)A1;
    struct MD *m = md_of(A2);
    if (!e || !m || !e->rd || i < 0 || i >= e->ntracks) {
        RET(ST_INVALID);
        return;
    }
    Track *tr = &e->tr[i];
    md_clear(m);
    md_set_str(m, "mime", tr->mime);
    md_set_i64(m, "durationUs", e->duration_us);
    md_set_i32(m, "max-input-size", 0x10000);
    if (tr->kind == 0) {
        md_set_i32(m, "width", tr->w);
        md_set_i32(m, "height", tr->h);
        const char *name = strrchr(e->path, '/');
        md_set_i32(m, "frame-rate", name && !strncmp(name + 1, "ev", 2) ? 30 : (int)(tr->fps + 0.5));
    } else if (tr->kind == 1) {
        md_set_i32(m, "sample-rate", tr->rate);
        md_set_i32(m, "channel-count", tr->ch);
    }
    md_set_ptr(m, "nn-extractor", (uint64_t)(uintptr_t)e);
    md_set_i32(m, "nn-track", i);
    if (g_movie_log) printf("movie: GetTrackConfiguration(%d) -> %s\n", i, tr->mime);
    RET(ST_OK);
}

void ext_SelectTrack(Ctx *c) {
    Ext *e = ext_of(A0);
    if (!e) {
        RET(ST_INVALID);
        return;
    }
    ext_lock(e);
    int r = ext_select(e, (int)A1, 1);
    ext_unlock(e);
    RET(r);
}

void ext_UnselectTrack(Ctx *c) {
    Ext *e = ext_of(A0);
    if (!e) {
        RET(ST_INVALID);
        return;
    }
    ext_lock(e);
    int r = ext_select(e, (int)A1, 0);
    ext_unlock(e);
    RET(r);
}

void ext_SeekTo(Ctx *c) {
    Ext *e = ext_of(A0);
    if (!e || !e->rd) {
        RET(ST_INVALID);
        return;
    }
    ext_lock(e);
    release_pending(e);
    release_ahead(e, -1);
    e->gen++;
    int ok = src_seek(e, (int64_t)A1);
    e->eos = 0;
    for (int i = 0; i < e->ntracks; i++) e->tr[i].eos = 0;
    ext_unlock(e);
    printf("movie: SeekTo(%.3f s)%s\n", (int64_t)A1 / 1e6, ok ? "" : " FAILED");
    RET(ok ? ST_OK : ST_FAILED);
}

void ext_GetTrackIndexForAvailableData(Ctx *c) {
    Ext *e = ext_of(A0);
    if (!e || !A1) {
        RET(ST_INVALID);
        return;
    }
    ext_lock(e);
    int r = ext_fill(e);
    if (r == ST_OK) wr64(A1, (uint64_t)e->pend_track);
    ext_unlock(e);
    RET(r);
}

void ext_Read(Ctx *c) {
    Ext *e = ext_of(A0);
    uint64_t b = A1;
    if (!e || !b) {
        RET(ST_INVALID);
        return;
    }
    ext_lock(e);
    int r = ext_fill(e);
    if (r == ST_OK) {
        uint64_t base = rd64(b + B_BASE);
        uint64_t cap = rd64(b + B_CAP);
        if (base && cap >= sizeof(Token) && !e->pend_consumed) {
            Token t = {TOKEN_MAGIC, e->pending, e->pend_us, e->gen};
            memcpy((void *)(uintptr_t)base, &t, sizeof(t));
            wr32(b + B_OFFSET, 0);
            wr32(b + B_SIZE, (uint32_t)sizeof(t));
            wr64(b + B_I64, (uint64_t)e->pend_us);
            e->pend_consumed = 1;
        } else {
            r = ST_FAILED;
        }
    }
    ext_unlock(e);
    RET(r);
}

void ext_Advance(Ctx *c) {
    Ext *e = ext_of(A0);
    if (!e) {
        RET(ST_INVALID);
        return;
    }
    ext_lock(e);
    release_pending(e);
    ext_unlock(e);
    RET(ST_OK);
}

void ext_GetSampleTime(Ctx *c) {
    Ext *e = ext_of(A0);
    if (!e || !A1) {
        RET(ST_INVALID);
        return;
    }
    ext_lock(e);
    int r = e->have_pending ? ST_OK : ext_fill(e);
    wr64(A1, (uint64_t)(r == ST_OK ? e->pend_us : -1));
    ext_unlock(e);
    RET(r);
}

void ext_GetSampleMetaData(Ctx *c) {
    Ext *e = ext_of(A0);
    struct MD *m = md_of(A1);
    if (!e || !m) {
        RET(ST_INVALID);
        return;
    }
    ext_lock(e);
    md_clear(m);
    if (e->have_pending) {
        md_set_i64(m, "timeUs", e->pend_us);
        md_set_i32(m, "track-index", e->pend_track);
        md_set_i32(m, "is-sync-frame", 1);
    }
    ext_unlock(e);
    RET(ST_OK);
}

void ext_GetBufferedRange(Ctx *c) {
    Ext *e = ext_of(A0);
    if (!e) {
        RET(ST_INVALID);
        return;
    }
    if (A1) wr64(A1, 0);
    if (A2) wr64(A2, (uint64_t)e->duration_us);
    RET(ST_OK);
}
