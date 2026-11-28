/* CerezaPC nn::movie FFmpeg Demux & Decode Engine
 * Linux First: Pure POSIX / FFmpeg, zero <windows.h> leakage.
 * Budget: <= 450 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/channel_layout.h>
#include "nnmovie_internal.h"

#define QMAX 512

struct AvSrc {
    unsigned char *data;
    size_t size, pos;
    AVIOContext *io;
    AVFormatContext *fmt;
    AVFrame *fr;
    AVPacket *pk;
    AVCodecContext *dec[MAX_TRACKS];
    struct SwsContext *sws[MAX_TRACKS];
    SwrContext *swr[MAX_TRACKS];
    AVPacket *q[MAX_TRACKS][QMAX];
    int qn[MAX_TRACKS];
    int flushed[MAX_TRACKS];
    int file_eof;
};

void ext_lock(Ext *e) {
    os_mutex_lock(&e->cs);
}

void ext_unlock(Ext *e) {
    os_mutex_unlock(&e->cs);
}

void release_pending(Ext *e) {
    if (e->have_pending && !e->pend_consumed && e->pending) hs_free(e->pending);
    if (e->have_pending) {
        e->ahead[e->pend_track].have = 0;
        e->ahead[e->pend_track].s = NULL;
    }
    e->have_pending = 0;
    e->pending = NULL;
    e->pend_consumed = 0;
}

void release_ahead(Ext *e, int track) {
    for (int i = 0; i < MAX_TRACKS; i++) {
        if (track >= 0 && i != track) continue;
        if (e->have_pending && e->pend_track == i) continue;
        if (e->ahead[i].have && e->ahead[i].s) hs_free(e->ahead[i].s);
        e->ahead[i].have = 0;
        e->ahead[i].s = NULL;
    }
}

static int av_read_cb(void *o, uint8_t *buf, int n) {
    struct AvSrc *a = (struct AvSrc *)o;
    if (a->pos >= a->size) return AVERROR_EOF;
    size_t k = (a->size - a->pos < (size_t)n) ? a->size - a->pos : (size_t)n;
    memcpy(buf, a->data + a->pos, k);
    a->pos += k;
    return (int)k;
}

static int64_t av_seek_cb(void *o, int64_t off, int whence) {
    struct AvSrc *a = (struct AvSrc *)o;
    if (whence & AVSEEK_SIZE) return (int64_t)a->size;
    int64_t p = ((whence & 3) == SEEK_CUR ? (int64_t)a->pos : (whence & 3) == SEEK_END ? (int64_t)a->size : 0) + off;
    if (p < 0 || p > (int64_t)a->size) return -1;
    a->pos = (size_t)p;
    return p;
}

static const char *av_mime(enum AVCodecID id) {
    switch (id) {
    case AV_CODEC_ID_VP9:    return "video/x-vnd.on2.vp9";
    case AV_CODEC_ID_VP8:    return "video/x-vnd.on2.vp8";
    case AV_CODEC_ID_H264:   return "video/avc";
    case AV_CODEC_ID_HEVC:   return "video/hevc";
    case AV_CODEC_ID_VORBIS: return "audio/vorbis";
    case AV_CODEC_ID_OPUS:   return "audio/opus";
    case AV_CODEC_ID_AAC:    return "audio/mp4a-latm";
    case AV_CODEC_ID_MP3:    return "audio/mpeg";
    default:                 return NULL;
    }
}

static void q_clear(struct AvSrc *a, int i) {
    for (int k = 0; k < a->qn[i]; k++) av_packet_free(&a->q[i][k]);
    a->qn[i] = 0;
}

int ext_open_bytes(Ext *e, unsigned char *data, size_t size) {
    struct AvSrc *a = (struct AvSrc *)calloc(1, sizeof(*a));
    unsigned char *iobuf = av_malloc(65536);
    a->data = data;
    a->size = size;
    a->io = avio_alloc_context(iobuf, 65536, 0, a, av_read_cb, NULL, av_seek_cb);
    a->fmt = avformat_alloc_context();
    a->fmt->pb = a->io;
    int r = avformat_open_input(&a->fmt, NULL, NULL, NULL);
    if (r < 0 || avformat_find_stream_info(a->fmt, NULL) < 0) {
        printf("movie: FFmpeg cannot open %s (%zu bytes): %d\n", e->path, size, r);
        if (r >= 0) avformat_close_input(&a->fmt);
        else avformat_free_context(a->fmt);
        av_freep(&a->io->buffer);
        avio_context_free(&a->io);
        free(a->data);
        free(a);
        return 0;
    }
    a->fr = av_frame_alloc();
    a->pk = av_packet_alloc();
    e->rd = a;
    e->duration_us = a->fmt->duration > 0 ? a->fmt->duration : 0;
    e->ntracks = 0;
    for (unsigned i = 0; i < a->fmt->nb_streams && i < MAX_TRACKS; i++) {
        AVCodecParameters *cp = a->fmt->streams[i]->codecpar;
        Track *tr = &e->tr[e->ntracks++];
        const char *mime = av_mime(cp->codec_id);
        memset(tr, 0, sizeof(*tr));
        if (cp->codec_type == AVMEDIA_TYPE_VIDEO) {
            AVRational fr = a->fmt->streams[i]->avg_frame_rate;
            tr->kind = 0;
            tr->w = cp->width;
            tr->h = cp->height;
            tr->fps = fr.den ? av_q2d(fr) : 0.0;
            snprintf(tr->mime, sizeof(tr->mime), "%s", mime ? mime : "video/unknown");
        } else if (cp->codec_type == AVMEDIA_TYPE_AUDIO) {
            tr->kind = 1;
            tr->rate = cp->sample_rate;
            tr->ch = cp->ch_layout.nb_channels;
            snprintf(tr->mime, sizeof(tr->mime), "%s", mime ? mime : "audio/unknown");
        } else {
            tr->kind = 2;
            strcpy(tr->mime, "application/octet-stream");
        }
        a->fmt->streams[i]->discard = AVDISCARD_ALL;
    }
    printf("movie: opened %s with FFmpeg: %zu bytes, %.1f s, %d tracks:", e->path, size, e->duration_us / 1e6, e->ntracks);
    for (int i = 0; i < e->ntracks; i++) {
        Track *tr = &e->tr[i];
        if (tr->kind == 0) printf("  [%d] %s %dx%d %.2f fps", i, tr->mime, tr->w, tr->h, tr->fps);
        else if (tr->kind == 1) printf("  [%d] %s %d Hz %d ch", i, tr->mime, tr->rate, tr->ch);
        else printf("  [%d] %s", i, tr->mime);
    }
    printf("\n");
    return 1;
}

void dec_close(struct AvSrc *a, int i) {
    avcodec_free_context(&a->dec[i]);
    sws_freeContext(a->sws[i]);
    a->sws[i] = NULL;
    swr_free(&a->swr[i]);
    q_clear(a, i);
    a->flushed[i] = 0;
}

int ext_select(Ext *e, int i, int on) {
    if (!e->rd || i < 0 || i >= e->ntracks) return ST_INVALID;
    struct AvSrc *a = e->rd;
    Track *tr = &e->tr[i];
    AVStream *st = a->fmt->streams[i];
    int ok = 1;
    if (on && !a->dec[i] && tr->kind != 2) {
        const AVCodec *cd = avcodec_find_decoder(st->codecpar->codec_id);
        AVCodecContext *cc = cd ? avcodec_alloc_context3(cd) : NULL;
        if (cc) cc->thread_count = 0;
        if (!cc || avcodec_parameters_to_context(cc, st->codecpar) < 0 || avcodec_open2(cc, cd, NULL) < 0) {
            printf("movie: track %d (%s): no FFmpeg decoder; track left unselected\n", i, tr->mime);
            avcodec_free_context(&cc);
            ok = 0;
        } else a->dec[i] = cc;
    }
    if (!on || !ok) dec_close(a, i);
    st->discard = on && ok ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
    if (e->have_pending && e->pend_track == i) release_pending(e);
    release_ahead(e, i);
    tr->selected = on && ok;
    tr->eos = 0;
    printf("movie: %s track %d (%s)%s\n", on ? "selected" : "unselected", i, tr->mime, ok ? "" : " FAILED");
    return ok ? ST_OK : ST_UNSUPPORTED;
}

static Sample *av_sample(struct AvSrc *a, int i, AVFrame *f) {
    Sample *s = (Sample *)calloc(1, sizeof(*s));
    if (a->dec[i]->codec_type == AVMEDIA_TYPE_VIDEO) {
        int w = f->width, h = f->height;
        a->sws[i] = sws_getCachedContext(a->sws[i], w, h, (enum AVPixelFormat)f->format,
                                         w, h, AV_PIX_FMT_NV12, SWS_BILINEAR, NULL, NULL, NULL);
        s->len = (size_t)w * h + (size_t)w * ((h + 1) / 2);
        s->data = malloc(s->len);
        uint8_t *dst[4] = {s->data, s->data + (size_t)w * h, NULL, NULL};
        int ds[4] = {w, w, 0, 0};
        if (!a->sws[i] || sws_scale(a->sws[i], (const uint8_t *const *)f->data, f->linesize, 0, h, dst, ds) <= 0) {
            memset(s->data, 0, s->len);
        }
    } else {
        AVCodecContext *cc = a->dec[i];
        if (!a->swr[i]) {
            swr_alloc_set_opts2(&a->swr[i], &cc->ch_layout, AV_SAMPLE_FMT_S16, cc->sample_rate,
                                &cc->ch_layout, cc->sample_fmt, cc->sample_rate, 0, NULL);
            if (a->swr[i] && swr_init(a->swr[i]) < 0) swr_free(&a->swr[i]);
        }
        int ch = cc->ch_layout.nb_channels > 0 ? cc->ch_layout.nb_channels : 2;
        s->data = malloc((size_t)f->nb_samples * ch * 2 + 16);
        uint8_t *out = s->data;
        int n = a->swr[i] ? swr_convert(a->swr[i], &out, f->nb_samples,
                                        (const uint8_t **)f->extended_data, f->nb_samples) : 0;
        s->len = n > 0 ? (size_t)n * ch * 2 : 0;
    }
    return s;
}

int src_read(Ext *e, int i, Sample **out, int64_t *us) {
    struct AvSrc *a = e->rd;
    AVCodecContext *cc = a->dec[i];
    *out = NULL;
    if (!cc) return 1;
    for (;;) {
        int r = avcodec_receive_frame(cc, a->fr);
        if (r == 0) {
            int64_t pts = a->fr->best_effort_timestamp;
            *us = (pts == AV_NOPTS_VALUE) ? 0 : av_rescale_q(pts, a->fmt->streams[i]->time_base, (AVRational){1, 1000000});
            *out = av_sample(a, i, a->fr);
            av_frame_unref(a->fr);
            return 0;
        }
        if (r == AVERROR_EOF) return 1;
        if (r != AVERROR(EAGAIN)) {
            printf("movie: FFmpeg decoding of track %d failed: %d\n", i, r);
            return -1;
        }
        AVPacket *pk = NULL;
        if (a->qn[i]) {
            pk = a->q[i][0];
            memmove(&a->q[i][0], &a->q[i][1], sizeof(pk) * (size_t)--a->qn[i]);
        } else {
            while (!a->file_eof) {
                if (av_read_frame(a->fmt, a->pk) < 0) {
                    a->file_eof = 1;
                    break;
                }
                int si = a->pk->stream_index;
                if (si == i) {
                    pk = av_packet_clone(a->pk);
                    av_packet_unref(a->pk);
                    break;
                }
                if (si >= 0 && si < MAX_TRACKS && si < e->ntracks && e->tr[si].selected) {
                    if (a->qn[si] == QMAX) {
                        av_packet_free(&a->q[si][0]);
                        memmove(&a->q[si][0], &a->q[si][1], sizeof(pk) * (QMAX - 1));
                        a->qn[si]--;
                    }
                    a->q[si][a->qn[si]++] = av_packet_clone(a->pk);
                }
                av_packet_unref(a->pk);
            }
        }
        if (pk) {
            r = avcodec_send_packet(cc, pk);
            av_packet_free(&pk);
            if (r < 0 && r != AVERROR(EAGAIN)) {
                printf("movie: FFmpeg rejects a packet of track %d: %d\n", i, r);
                return -1;
            }
        } else if (!a->flushed[i]) {
            avcodec_send_packet(cc, NULL);
            a->flushed[i] = 1;
        } else {
            return 1;
        }
    }
}

int src_seek(Ext *e, int64_t us) {
    struct AvSrc *a = e->rd;
    int r = av_seek_frame(a->fmt, -1, us, AVSEEK_FLAG_BACKWARD);
    for (int i = 0; i < MAX_TRACKS; i++) {
        if (a->dec[i]) avcodec_flush_buffers(a->dec[i]);
        q_clear(a, i);
        a->flushed[i] = 0;
    }
    a->file_eof = 0;
    return (r >= 0);
}

void src_close(Ext *e) {
    struct AvSrc *a = e->rd;
    if (!a) return;
    for (int i = 0; i < MAX_TRACKS; i++) dec_close(a, i);
    av_frame_free(&a->fr);
    av_packet_free(&a->pk);
    avformat_close_input(&a->fmt);
    if (a->io) {
        av_freep(&a->io->buffer);
        avio_context_free(&a->io);
    }
    free(a->data);
    free(a);
    e->rd = NULL;
}

int ext_fill(Ext *e) {
    if (e->have_pending) return ST_OK;
    {
        static int skip = -1;
        if (skip < 0) {
            const char *v = getenv("WT_SKIP_MOVIES");
            skip = v && atoi(v) != 0;
        }
        static unsigned long long keep = 0;
        if (skip > 0 && !keep) {
            const char *v = getenv("WT_SKIP_MOVIES");
            keep = atoi(v) > 1 ? (unsigned long long)atoi(v) : 12;
        }
        if (skip && e->samples_read >= keep) {
            if (!e->eos) printf("movie: WT_SKIP_MOVIES: end of stream after %llu samples\n", e->samples_read);
            e->eos = 1;
            return ST_END;
        }
    }
    if (e->eos || !e->rd) return ST_END;
    int best = -1;
    for (int i = 0; i < e->ntracks; i++) {
        Track *tr = &e->tr[i];
        if (!tr->selected) continue;
        for (int guard = 0; !e->ahead[i].have && !tr->eos && guard < 256; guard++) {
            Sample *s = NULL;
            int64_t us = 0;
            int r = src_read(e, i, &s, &us);
            {
                static int fail_at = -1;
                if (fail_at < 0) {
                    const char *v = getenv("WT_MOVIE_FAIL_AT");
                    fail_at = v ? atoi(v) : 0;
                }
                if (fail_at > 0 && e->samples_read >= (unsigned long long)fail_at) {
                    if (s) { hs_free(s); s = NULL; }
                    r = -1;
                }
            }
            if (r < 0) {
                tr->failed = 1;
                printf("movie: reading track %d failed after %llu samples: treating as its end\n", i, e->samples_read);
                tr->eos = 1;
                break;
            }
            if (r > 0) {
                tr->eos = 1;
                break;
            }
            if (!s) continue;
            e->ahead[i].have = 1;
            e->ahead[i].s = s;
            e->ahead[i].us = us;
            e->samples_read++;
        }
        if (e->ahead[i].have && (best < 0 || e->ahead[i].us < e->ahead[best].us)) best = i;
    }
    if (best < 0) {
        if (!e->eos) printf("movie: end of stream after %llu samples\n", e->samples_read);
        e->eos = 1;
        return ST_END;
    }
    e->have_pending = 1;
    e->pending = e->ahead[best].s;
    e->pend_track = best;
    e->pend_us = e->ahead[best].us;
    e->pend_consumed = 0;
    return ST_OK;
}
