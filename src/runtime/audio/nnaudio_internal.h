/* nn::audio and nn::codec: contract between the modules (included only by them).
 *   nnaudio.c          orchestrator: register_audio_imports (and the guest-side notes on how a game drives AudioOut)
 *   nnaudio_out.c      AudioOut: the buffer queue, waveOut, the clock-driven mode, the audio thread, audio_report
 *   nnaudio_pcm.c      samples: the stereo copy (6 -> 2 mix-down, volume), WT_AUDIO_TONE, the WT_WAV dump
 *   nnaudio_device.c   the output device: its names, its volume, the Windows default-device notification
 *   nncodec_opus.c     nn::codec::HardwareOpusDecoder on libopus loaded at run time */
#ifndef NNAUDIO_INTERNAL_H
#define NNAUDIO_INTERNAL_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <mmsystem.h>
#include "runtime.h"
#include "hostrt.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define A4 (c->x[4])
#define A5 (c->x[5])
#define A6 (c->x[6])
#define RET(v) (c->x[0] = (uint64_t)(v))

void os_init_event(uint64_t key, int autoclear);
void os_signal_event(uint64_t key);

#define BUF_NEXT 0x00
#define BUF_DATA 0x08
#define BUF_CAPACITY 0x10
#define BUF_SIZE 0x18
#define BUF_OFFSET 0x20
#define SLOTS 64                                      /* more than the game's maximum of 16 buffers */

typedef struct {
    WAVEHDR hdr;
    int16_t *pcm;                                     /* host copy, stereo */
    size_t capacity;                                  /* bytes allocated for pcm */
    uint64_t guest;                                   /* the guest's AudioOutBuffer */
    LONGLONG due;                                     /* clock-driven mode: when it has been "played" */
    unsigned frames;
    int prepared;
} Slot;

/* nnaudio_out.c */
extern CRITICAL_SECTION nnaudio_lock;                 /* the AudioOut state; also the Opus vtable's first build */
void nnaudio_out_init(void);                          /* the lock, the clock, the audio thread */
void nnaudio_register_out_imports(void);

/* nnaudio_pcm.c */
unsigned nnaudio_convert(Slot *s, const int16_t *in, size_t bytes, int channels, float volume, unsigned *peak_out);
unsigned nnaudio_add_tone(int16_t *pcm, unsigned frames, unsigned peak, int rate);
void nnaudio_wav_open(const char *path, int rate);    /* WT_WAV: once per run */
void nnaudio_wav_append(const int16_t *pcm, unsigned frames, int rate);
void nnaudio_wav_update(int rate);                    /* rewrites the header so the file is valid as it is */

/* nnaudio_device.c */
extern float nnaudio_volume;                          /* output volume of the active device */
void nnaudio_register_device_imports(void);

/* nncodec_opus.c */
void nncodec_register_opus_imports(void);

#endif
