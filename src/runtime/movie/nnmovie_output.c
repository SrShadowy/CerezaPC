/* CerezaPC nn::movie Decoder output queue and format subsystem
 * Linux First: Pure POSIX, zero <windows.h> leakage.
 * Budget: <= 350 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nnmovie_dec.h"

int dec_pump(Dec *d) {
    int ev = 0;
    while (d->dec_n > 0) {
        int o = -1;
        for (int i = 0; i < d->nout; i++) {
            if (d->out[i].state == OUT_FREE) {
                o = i;
                break;
            }
        }
        if (o < 0) break;
        int in = d->dec_list[0];
        memmove(d->dec_list, d->dec_list + 1, (size_t)(d->dec_n - 1) * sizeof(d->dec_list[0]));
        d->dec_n--;
        d->out[o].s = d->in_data[in].s;
        d->out[o].ts = d->in_data[in].ts;
        d->out[o].flags = d->in_data[in].flags;
        d->out[o].state = OUT_READY;
        d->out_list[d->out_n++] = o;
        memset(&d->in_data[in], 0, sizeof(d->in_data[in]));
        d->in_state[in] = IN_OFFERED;
        d->in_list[d->in_n++] = in;
        ev |= 3;
    }
    return ev;
}

int fmt_event_wanted(const Dec *d) {
    static int video_only = -1;
    if (video_only < 0) video_only = (getenv("WT_MOVIE_NO_AUDIO_FORMAT_EVENT") != NULL);
    return (d->is_video || !video_only) && !d->fmt_signalled;
}

static void dec_fill_format(Dec *d, struct MD *m) {
    md_clear(m);
    if (d->is_video) {
        int w = d->w, h = d->h;
        md_set_str(m, "mime", "video/raw");
        md_set_i32(m, "width", w);
        md_set_i32(m, "height", h);
        md_set_i32(m, "stride", w);
        md_set_i32(m, "slice-height", h);
        md_set_i32(m, "crop-width", w);
        md_set_i32(m, "crop-height", h);
        md_set_i32(m, "color-format", 21);
        md_set_i32(m, "nv12-width", w);
        md_set_i32(m, "nv12-height", h);
        md_set_i32(m, "nv12-y-stride", w);
        md_set_i32(m, "nv12-uv-stride", w);
        md_set_i32(m, "nv12-y-offset", 0);
        md_set_i32(m, "nv12-uv-offset", w * h);
        md_set_i32(m, "nv12-colorspace", 0);
    } else {
        md_set_str(m, "mime", "audio/raw");
        md_set_i32(m, "sample-rate", d->rate);
        md_set_i32(m, "channel-count", d->ch);
        md_set_i32(m, "pcm-encoding", 2);
    }
}

void dec_GetOutputFormat(Ctx *c) {
    Dec *d = dec_of(A0);
    struct MD *m = md_of(A1);
    if (!d || !m) { RET(ST_INVALID); return; }
    dec_fill_format(d, m);
    RET(ST_OK);
}

void dec_GetOutputBufferFormat(Ctx *c) {
    Dec *d = dec_of(A0);
    struct MD *m = md_of(A2);
    if (!d || !m) { RET(ST_INVALID); return; }
    dec_fill_format(d, m);
    RET(ST_OK);
}

void dec_AcquireOutputBufferIndex(Ctx *c) {
    Dec *d = dec_of(A0);
    if (!d || !A1 || !A2 || !A3 || !A4) { RET(ST_INVALID); return; }
    dec_lock(d);
    dec_error_check(d);
    int r = ST_NO_OUTPUT, idx = -1;
    int64_t ts = 0;
    uint32_t flags = 0;
    int more = 0;
    if (d->out_n > 0) {
        idx = d->out_list[0];
        memmove(d->out_list, d->out_list + 1, (size_t)(d->out_n - 1) * sizeof(d->out_list[0]));
        more = --d->out_n;
        OutBuf *s = &d->out[idx];
        s->state = OUT_CLIENT;
        ts = s->ts;
        flags = s->flags;
        d->out_count++;
        r = ST_OK;
    }
    dec_unlock(d);
    wr32(A1, (uint32_t)idx);
    wr64(A2, (uint64_t)ts);
    wr32(A3, flags);
    wr32(A4, (uint32_t)more);
    dlog(d, "AcquireOutput -> %d t=%.3f flags %x (more %d)", idx, ts / 1e6, flags, more);
    RET(r);
}

static size_t copy_sample(Dec *d, OutBuf *s, unsigned char *dst, size_t cap) {
    if (!s->s || !s->s->data) return 0;
    size_t n = (s->s->len < cap) ? s->s->len : cap;
    if (s->s->len > cap && !d->warned_small) {
        d->warned_small = 1;
        printf("movie: game buffer (%zu bytes) is smaller than decoded %s (%zu)\n",
               cap, d->is_video ? "frame" : "block", s->s->len);
    }
    if (d->is_video && s->s->len > cap) return 0;
    memcpy(dst, s->s->data, n);
    return n;
}

void dec_GetOutputBuffer(Ctx *c) {
    Dec *d = dec_of(A0);
    int i = (int)A1;
    uint64_t b = A2;
    if (!d || !b || i < 0 || i >= d->nout) { RET(ST_INVALID); return; }
    dec_lock(d);
    OutBuf *s = &d->out[i];
    int r = ST_OK;
    if (s->state != OUT_CLIENT) {
        r = ST_INVALID;
    } else {
        uint64_t base = rd64(b + B_BASE), cap = rd64(b + B_CAP);
        size_t n = base ? copy_sample(d, s, (unsigned char *)(uintptr_t)base, (size_t)cap) : 0;
        wr32(b + B_OFFSET, 0);
        wr32(b + B_SIZE, (uint32_t)n);
        wr64(b + B_I64, (uint64_t)s->ts);
        wr32(b + B_U32, s->flags);
        if (n) d->copied++;
        if (d->copied == 1 && n) {
            printf("movie: Decoder(%s): first frame copied to game (%zu bytes, t=%.3f s)\n",
                   d->is_video ? "video" : "audio", n, s->ts / 1e6);
        } else if (d->is_video && d->copied % 300 == 0 && n) {
            printf("movie: %llu video frames delivered (t=%.1f s)\n", d->copied, s->ts / 1e6);
        }
    }
    dec_unlock(d);
    RET(r);
}

void dec_GetOutputBufferWithFormat(Ctx *c) {
    Dec *d = dec_of(A0);
    struct MD *m = md_of(A3);
    if (d && m) dec_fill_format(d, m);
    dec_GetOutputBuffer(c);
}

void dec_GetOutputBufferSize(Ctx *c) {
    Dec *d = dec_of(A0);
    if (!d || !A1) { RET(ST_INVALID); return; }
    int size = d->is_video ? d->w * d->h + 2 * ((d->w + 1) / 2) * ((d->h + 1) / 2) : 0x8000;
    wr32(A1, (uint32_t)size);
    if (A2) wr32(A2, 1);
    RET(ST_OK);
}

void dec_ReleaseOutputBufferIndex(Ctx *c) {
    Dec *d = dec_of(A0);
    int i = (int)A1;
    if (!d || i < 0 || i >= d->nout) { RET(ST_INVALID); return; }
    dec_lock(d);
    OutBuf *s = &d->out[i];
    int ev = 0, ok = (s->state == OUT_CLIENT);
    if (ok) {
        if (s->s) hs_free(s->s);
        memset(s, 0, sizeof(*s));
        ev = dec_pump(d);
    }
    dec_unlock(d);
    dlog(d, "ReleaseOutput %d%s", i, ok ? "" : " IGNORED");
    dec_signal(d, ev);
    RET(ST_OK);
}
