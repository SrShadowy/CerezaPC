/* CerezaPC nn::movie internal decoder & queue structures
 * Linux First: Pure POSIX, zero <windows.h> leakage.
 * Budget: <= 120 lines. */
#ifndef CEREZA_NNMOVIE_DEC_H
#define CEREZA_NNMOVIE_DEC_H

#include "nnmovie_internal.h"
#include <stdarg.h>
#include <unistd.h>
#include <time.h>

void os_signal_event(uint64_t key); /* os_threads.c */

enum { IN_CODEC = 0, IN_OFFERED, IN_CLIENT, IN_DECODING };
enum { OUT_FREE = 0, OUT_READY, OUT_CLIENT };

#define MAX_IN  16
#define MAX_OUT 64

typedef struct {
    int state;
    Sample *s;
    int64_t ts;
    uint32_t flags;
} OutBuf;

struct Dec {
    os_mutex_t cs;
    int type, fmt, mode, is_video;
    Ext *ext;
    int track;
    uint64_t events;
    int started, flushed, fmt_signalled;
    int nin, nout;
    unsigned char in_state[MAX_IN];
    int in_list[MAX_IN], in_n;
    struct {
        Sample *s;
        int64_t ts;
        uint32_t flags;
    } in_data[MAX_IN];
    int dec_list[MAX_IN], dec_n;
    OutBuf out[MAX_OUT];
    int out_list[MAX_OUT], out_n;
    unsigned char *mem;
    int w, h, rate, ch;
    unsigned long long in_count, out_count, copied, dropped, flushes;
    int warned_small, warned_token;
    uint32_t last_error;
};

static inline Dec *dec_of(uint64_t guest) {
    return guest ? (Dec *)(uintptr_t)rd64(guest + 8) : NULL;
}

static inline void dec_lock(Dec *d) {
    os_mutex_lock(&d->cs);
}

static inline void dec_unlock(Dec *d) {
    os_mutex_unlock(&d->cs);
}

static inline void signal_event(Dec *d, int which) {
    if (!d->events) return;
    uint64_t ev = rd64(d->events + (uint64_t)which * 8);
    if (ev) os_signal_event(ev);
}

static inline void dec_signal(Dec *d, int ev) {
    if (ev & 2) signal_event(d, 1);
    if (ev & 1) signal_event(d, 0);
}

void dlog(Dec *d, const char *fmt, ...);
void dec_release_all(Dec *d);
void dec_error_check(Dec *d);
int  dec_pump(Dec *d);
int  fmt_event_wanted(const Dec *d);

#endif /* CEREZA_NNMOVIE_DEC_H */
