/* CerezaPC nn::movie Decoder lifecycle & input feeder
 * Linux First: Pure POSIX, zero <windows.h> leakage.
 * Budget: <= 350 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>
#include "nnmovie_dec.h"

void dlog(Dec *d, const char *fmt, ...) {
    if (!g_movie_log) return;
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t ms = (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
    printf("movie[%5u %8llu] %c%04llx %s\n", (unsigned)getpid(), (unsigned long long)ms,
           d->is_video ? 'V' : 'A', (unsigned long long)((uintptr_t)d >> 4 & 0xffff), line);
}

void dec_release_all(Dec *d) {
    for (int i = 0; i < d->nout; i++) {
        if (d->out[i].s) hs_free(d->out[i].s);
        memset(&d->out[i], 0, sizeof(d->out[i]));
    }
    for (int i = 0; i < d->nin; i++) {
        if (d->in_state[i] == IN_DECODING && d->in_data[i].s) hs_free(d->in_data[i].s);
        Token t;
        memcpy(&t, d->mem + (size_t)i * SLOT_BYTES, sizeof(t));
        if (t.magic == TOKEN_MAGIC && t.s) hs_free(t.s);
        memset(d->mem + (size_t)i * SLOT_BYTES, 0, SLOT_BYTES);
        memset(&d->in_data[i], 0, sizeof(d->in_data[i]));
        d->in_state[i] = IN_CODEC;
    }
    d->in_n = d->dec_n = d->out_n = 0;
}

void dec_error_check(Dec *d) {
    if (d->last_error || !d->ext || d->track < 0 || d->track >= d->ext->ntracks || !d->ext->tr[d->track].failed) {
        return;
    }
    d->last_error = ST_FAILED;
    printf("movie: decoder of track %d: codec error -> last error 0x%x, error event signalled\n", d->track, ST_FAILED);
    signal_event(d, 3);
}

Dec *dec_create(int type, int fmt, int mode, int n, uint64_t vtable) {
    (void)n;
    (void)vtable;
    Dec *d = (Dec *)calloc(1, sizeof(*d));
    os_mutex_init(&d->cs);
    d->type = type;
    d->fmt = fmt;
    d->mode = mode;
    d->is_video = (d->type >= 1 && d->type <= 3);
    d->nin = 8;
    d->nout = d->is_video ? 16 : 64;
    d->mem = (unsigned char *)calloc((size_t)d->nin, SLOT_BYTES);
    return d;
}

static void dec_dtor_common(Ctx *c, int deleting) {
    Dec *d = dec_of(A0);
    if (d) {
        dec_lock(d);
        dec_release_all(d);
        dec_unlock(d);
        os_mutex_destroy(&d->cs);
        printf("movie: Decoder(%s) destroyed: %llu in, %llu out, %llu copied, %llu refused, %llu flushes\n",
               d->is_video ? "video" : "audio", d->in_count, d->out_count, d->copied, d->dropped, d->flushes);
        free(d->mem);
        free(d);
        wr64(A0 + 8, 0);
    }
    if (deleting) {
        gcall(c, GAME_DELETE, A0, 0, 0, 0, 0);
    }
}

void dec_dtor(Ctx *c) { dec_dtor_common(c, 0); }
void dec_deleting_dtor(Ctx *c) { dec_dtor_common(c, 1); }

void dec_Configure(Ctx *c) {
    Dec *d = dec_of(A0);
    struct MD *m = md_of(A1);
    if (!d) { RET(ST_INVALID); return; }
    uint64_t ext = 0;
    int32_t track = -1, v = 0;
    const char *mime = "?";
    if (m) {
        md_get_ptr(m, "nn-extractor", &ext);
        md_get_i32(m, "nn-track", &track);
        md_get_str(m, "mime", &mime);
        if (md_get_i32(m, "width", &v)) d->w = v;
        if (md_get_i32(m, "height", &v)) d->h = v;
        if (md_get_i32(m, "sample-rate", &v)) d->rate = v;
        if (md_get_i32(m, "channel-count", &v)) d->ch = v;
    }
    d->ext = (Ext *)(uintptr_t)ext;
    d->track = track;
    printf("movie: Decoder(%s type %d, output format %d) configured for track %d (%s%s, %dx%d, %d Hz, %d ch)\n",
           d->is_video ? "video" : "audio", d->type, d->fmt, track, mime, ext ? "" : ", NO extractor link, ", d->w, d->h, d->rate, d->ch);
    if (!ext) { RET(ST_UNSUPPORTED); return; }
    RET(ST_OK);
}

void dec_RegisterClientEvents(Ctx *c) {
    Dec *d = dec_of(A0);
    if (!d) { RET(ST_INVALID); return; }
    dec_lock(d);
    d->events = A1;
    int ev = (d->in_n > 0 ? 1 : 0) | (d->out_n > 0 ? 2 : 0);
    dec_unlock(d);
    dec_signal(d, ev);
    RET(ST_OK);
}

void dec_Start(Ctx *c) {
    Dec *d = dec_of(A0);
    if (!d) { RET(ST_INVALID); return; }
    dec_lock(d);
    int offer = !d->started || d->flushed;
    if (offer) {
        dec_release_all(d);
        for (int i = 0; i < d->nin; i++) {
            d->in_state[i] = IN_OFFERED;
            d->in_list[i] = i;
        }
        d->in_n = d->nin;
    }
    d->started = 1;
    d->flushed = 0;
    int fmt = fmt_event_wanted(d);
    if (fmt) d->fmt_signalled = 1;
    dec_unlock(d);
    dlog(d, "Start%s", offer ? " (all input buffers offered)" : " (already running)");
    if (fmt) signal_event(d, 2);
    if (offer) signal_event(d, 0);
    RET(ST_OK);
}

static void dec_halt(Ctx *c, const char *what, int stop) {
    Dec *d = dec_of(A0);
    if (!d) { RET(ST_INVALID); return; }
    dec_lock(d);
    int held_in = 0, held_out = 0;
    for (int i = 0; i < d->nin; i++) held_in += (d->in_state[i] == IN_CLIENT);
    for (int i = 0; i < d->nout; i++) held_out += (d->out[i].state == OUT_CLIENT);
    int queued = d->out_n + d->dec_n;
    dec_release_all(d);
    d->flushed = 1;
    d->flushes++;
    if (stop) d->started = 0;
    dec_unlock(d);
    dlog(d, "%s: dropped %d decoded frames, voided %d in / %d out indices", what, queued, held_in, held_out);
    RET(ST_OK);
}

void dec_Stop(Ctx *c)  { dec_halt(c, "Stop", 1); }
void dec_Flush(Ctx *c) { dec_halt(c, "Flush", 0); }
void dec_Reset(Ctx *c) { dec_halt(c, "Reset", 1); }

void dec_GetLastError(Ctx *c) {
    Dec *d = dec_of(A0);
    RET(d ? d->last_error : ST_FAILED);
}

void dec_AcquireInputBufferIndex(Ctx *c) {
    Dec *d = dec_of(A0);
    if (!d || !A1 || !A2) { RET(ST_INVALID); return; }
    dec_lock(d);
    int found = -1, more = 0;
    if (d->in_n > 0) {
        found = d->in_list[0];
        memmove(d->in_list, d->in_list + 1, (size_t)(d->in_n - 1) * sizeof(d->in_list[0]));
        more = --d->in_n;
        d->in_state[found] = IN_CLIENT;
    }
    dec_unlock(d);
    wr32(A1, (uint32_t)found);
    wr32(A2, (uint32_t)more);
    dlog(d, "AcquireInput -> %d (more %d)", found, more);
    RET(found >= 0 ? ST_OK : ST_NO_INPUT);
}

void dec_GetInputBuffer(Ctx *c) {
    Dec *d = dec_of(A0);
    int i = (int)A1;
    uint64_t b = A2;
    if (!d || !b || i < 0 || i >= d->nin) { RET(ST_INVALID); return; }
    buf_release(c, b);
    dec_lock(d);
    int owned = (d->in_state[i] == IN_CLIENT);
    dec_unlock(d);
    if (!owned) { RET(ST_FAILED); return; }
    wr64(b + B_BASE, (uint64_t)(uintptr_t)(d->mem + (size_t)i * SLOT_BYTES));
    wr64(b + B_CAP, SLOT_BYTES);
    wr32(b + B_OFFSET, 0);
    wr32(b + B_SIZE, 0);
    RET(ST_OK);
}

void dec_SendInputBufferForDecode(Ctx *c) {
    Dec *d = dec_of(A0);
    int i = (int)A1, size = (int)A3;
    int64_t ts = (int64_t)A4;
    uint32_t flags = (uint32_t)c->x[5];
    if (!d || i < 0 || i >= d->nin) { RET(ST_INVALID); return; }
    dec_lock(d);
    dec_error_check(d);
    Sample *sample = NULL;
    int stale = 0;
    Token t;
    memcpy(&t, d->mem + (size_t)i * SLOT_BYTES, sizeof(t));
    memset(d->mem + (size_t)i * SLOT_BYTES, 0, sizeof(t));
    if (t.magic == TOKEN_MAGIC && t.s) {
        sample = t.s;
        if (ts <= 0) ts = t.ts;
        if (d->ext && t.gen != d->ext->gen) stale = 1;
    } else if (!(flags & FLAG_EOS) && !d->warned_token) {
        d->warned_token = 1;
        printf("movie: Decoder(%s): input buffer %d holds no sample token (size %d): dropped\n",
               d->is_video ? "video" : "audio", i, size);
    }
    if (d->in_state[i] != IN_CLIENT || stale) {
        if (sample) hs_free(sample);
        d->dropped++;
        int was = d->in_state[i];
        int ev = 0;
        if (was == IN_CLIENT) {
            d->in_state[i] = IN_OFFERED;
            d->in_list[d->in_n++] = i;
            ev = 1;
        }
        dec_unlock(d);
        dlog(d, "SendInput %d REFUSED (%s) t=%.3f flags %x", i,
             was != IN_CLIENT ? "index not held" : "pre-seek data", ts / 1e6, flags);
        dec_signal(d, ev);
        RET(was == IN_CLIENT ? ST_OK : ST_INVALID);
        return;
    }
    d->in_count++;
    if (!sample && !(flags & FLAG_EOS)) {
        d->dropped++;
        d->in_state[i] = IN_OFFERED;
        d->in_list[d->in_n++] = i;
        dec_unlock(d);
        signal_event(d, 0);
        RET(ST_OK);
        return;
    }
    d->in_data[i].s = sample;
    d->in_data[i].ts = ts;
    d->in_data[i].flags = flags & FLAG_EOS;
    d->in_state[i] = IN_DECODING;
    d->dec_list[d->dec_n++] = i;
    int first_fmt = fmt_event_wanted(d);
    if (first_fmt) d->fmt_signalled = 1;
    if (d->in_count == 1 || (flags & FLAG_EOS)) {
        printf("movie: Decoder(%s): %s queued (t=%.3f s)\n",
               d->is_video ? "video" : "audio", flags & FLAG_EOS ? "end of stream" : "first sample", ts / 1e6);
    }
    int ev = dec_pump(d);
    int waiting = d->dec_n, ready = d->out_n;
    dec_unlock(d);
    dlog(d, "SendInput %d t=%.3f flags %x (ready %d, waiting %d)", i, ts / 1e6, flags, ready, waiting);
    if (first_fmt) signal_event(d, 2);
    dec_signal(d, ev);
    RET(ST_OK);
}
