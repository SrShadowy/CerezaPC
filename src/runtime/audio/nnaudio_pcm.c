/* nn::audio samples: the host's stereo copy of a guest buffer (6 channels mixed down, the device volume applied), the
 * WT_AUDIO_TONE test tone and the WT_WAV dump of what is played. Contract: nnaudio_internal.h. */
#include "nnaudio_internal.h"

#define WAV_SECONDS 30

static FILE *g_wav;
static unsigned long long g_tone_phase;
static unsigned long long g_wav_bytes;

static void wav_header(int rate_in) {
    unsigned char h[44];
    uint32_t data = (uint32_t)g_wav_bytes, riff = data + 36, rate = (uint32_t)rate_in, bytes_per_sec = rate * 4;
    uint16_t fmt = 1, ch = 2, align = 4, bits = 16;
    uint32_t fmt_size = 16;
    memcpy(h, "RIFF", 4); memcpy(h + 4, &riff, 4); memcpy(h + 8, "WAVEfmt ", 8); memcpy(h + 16, &fmt_size, 4);
    memcpy(h + 20, &fmt, 2); memcpy(h + 22, &ch, 2); memcpy(h + 24, &rate, 4); memcpy(h + 28, &bytes_per_sec, 4);
    memcpy(h + 32, &align, 2); memcpy(h + 34, &bits, 2); memcpy(h + 36, "data", 4); memcpy(h + 40, &data, 4);
    fseek(g_wav, 0, SEEK_SET);
    fwrite(h, 1, sizeof h, g_wav);
    fseek(g_wav, 0, SEEK_END);
    fflush(g_wav);
}

static int16_t sat16(int v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

/* Copies a guest buffer to host stereo samples; returns the number of frames and the peak amplitude. */
unsigned nnaudio_convert(Slot *s, const int16_t *in, size_t bytes, int channels, float volume, unsigned *peak_out) {
    unsigned frames = (unsigned)(bytes / (2u * (unsigned)channels)), peak = 0;
    size_t need = (size_t)frames * 4;
    if (need > s->capacity || !s->pcm) {
        free(s->pcm);
        s->capacity = need < 4096 ? 4096 : need;
        s->pcm = malloc(s->capacity);
    }
    int16_t *out = s->pcm;
    for (unsigned i = 0; i < frames; i++) {
        float l, r;
        if (channels == 6) {                        /* FL FR FC LFE RL RR */
            const int16_t *p = in + (size_t)i * 6;
            l = p[0] + 0.707f * p[2] + 0.251f * p[3] + 0.707f * p[4];
            r = p[1] + 0.707f * p[2] + 0.251f * p[3] + 0.707f * p[5];
        } else if (channels == 1) {
            l = r = in[i];
        } else {
            const int16_t *p = in + (size_t)i * (unsigned)channels;
            l = p[0];
            r = p[1];
        }
        int li = (int)(l * volume), ri = (int)(r * volume);
        out[i * 2] = sat16(li);
        out[i * 2 + 1] = sat16(ri);
        unsigned a = (unsigned)abs(out[i * 2]), b = (unsigned)abs(out[i * 2 + 1]);
        if (a > peak) peak = a;
        if (b > peak) peak = b;
    }
    *peak_out = peak;
    return frames;
}

/* WT_AUDIO_TONE: a quiet 440 Hz tone over the first second, to check the host output path by ear. */
unsigned nnaudio_add_tone(int16_t *pcm, unsigned frames, unsigned peak, int rate) {
    for (unsigned i = 0; i < frames; i++, g_tone_phase++) {
        int v = (int)(3000.0 * sin(6.283185307179586 * 440.0 * (double)g_tone_phase / rate));
        for (int k = 0; k < 2; k++) {
            pcm[i * 2 + k] = sat16(pcm[i * 2 + k] + v);
            unsigned a = (unsigned)abs(pcm[i * 2 + k]);
            if (a > peak) peak = a;
        }
    }
    return peak;
}

void nnaudio_wav_open(const char *path, int rate) {
    if (g_wav) return;
    g_wav = fopen(path, "wb");
    g_wav_bytes = 0;
    if (g_wav) wav_header(rate);
}

void nnaudio_wav_append(const int16_t *pcm, unsigned frames, int rate) {
    if (g_wav && g_wav_bytes < (unsigned long long)WAV_SECONDS * (unsigned)rate * 4) {
        fwrite(pcm, 4, frames, g_wav);
        g_wav_bytes += (unsigned long long)frames * 4;
    }
}

void nnaudio_wav_update(int rate) {
    if (g_wav) wav_header(rate);
}
