/* nn::audio AudioOut on waveOut: the queue of appended buffers, their release in order once played (or by the clock
 * without a device), the host lead for devices that report late, the audio thread (statistics, the guest's event) and
 * the end-of-run audio_report. Notes on the guest side: nnaudio.c. Contract: nnaudio_internal.h. */
#include "nnaudio_internal.h"

CRITICAL_SECTION nnaudio_lock;
static uint64_t g_event;
static int g_rate = 48000, g_channels = 2, g_open, g_started;
static HWAVEOUT g_wave;
static HANDLE g_wake;
static Slot g_slots[SLOTS];
static unsigned g_head, g_tail;                       /* playing queue: slots head..tail-1 (mod SLOTS) */
static uint64_t g_released[SLOTS];
static unsigned g_rel_head, g_rel_tail;
static LARGE_INTEGER g_freq;
static LONGLONG g_clock_due;
/* statistics, protected by nnaudio_lock */
static unsigned long long g_total_appended, g_total_released, g_total_dropped, g_nonsilent_seconds;
static unsigned g_sec_appended, g_sec_released, g_sec_peak, g_sec_polls, g_sec_empty;
/* Underruns (bounded round 2026-10-09): the device played every buffer it had while the output was started, i.e. the
 * game did not append the next one in time; the listener hears a gap until the next AppendAudioOutBuffer. Counted from
 * the first buffer with sound on (before it the game's mixer may legitimately idle). audio_report prints them. */
static unsigned long long g_underruns, g_underrun_ticks, g_underrun_longest;
static LONGLONG g_empty_since;
static unsigned g_queue_max;
/* A second, stricter measure: at an append, the DEVICE's own play position (waveOutGetPosition, samples) had already
 * reached the end of everything handed to it: the output really ran out of samples (waveOut marks a buffer "done" when
 * its own pipeline has taken it, which can be earlier than the moment it is heard). */
static unsigned long long g_frames_submitted, g_starved;
/* Host lead. The game owns 4 buffers of 512 frames (42.7 ms) and normally gets one back when the device
 * reports it done. One PC's device reported them four at a time, only after all had played: silence until the game had
 * mixed again, 4 buffers every 60 ms instead of every 42.7 (slow, crackling sound). When the queue empties although the
 * game answers at once, g_lead grows (6, 8 .. 16 buffers): then a buffer also goes back as soon as it is copied, while the
 * device has fewer than g_lead buffers ahead of its own play position. 0 (every healthy device): nothing changes.
 * shortcut: the lead never shrinks again in a run, add that if a device is found that only misbehaves for a while. */
static unsigned g_relc;                               /* slots before this one have had their guest buffer released */
static unsigned g_lead, g_out;                        /* g_out: released buffers the game has not appended again yet */
static int g_tone_left, g_heard;

static LONGLONG now_ticks(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }

/* Moves the buffers that have finished playing to the released list. Returns how many. Caller holds nnaudio_lock. */
static int collect_finished(int everything) {
    int n = 0, done = 0;
    LONGLONG now = now_ticks();
    while (g_head != g_tail) {
        Slot *s = &g_slots[g_head % SLOTS];
        if (!everything) {
            if (s->prepared) { if (!(s->hdr.dwFlags & WHDR_DONE)) break; }
            else if (!g_started || now < s->due) break;
        }
        if (s->prepared) { waveOutUnprepareHeader(g_wave, &s->hdr, sizeof s->hdr); s->prepared = 0; }
        g_head++;
        done++;
    }
    int ahead = 1 << 30;                              /* frames the device has ahead of its play position; unknown = plenty */
    if (g_lead && g_wave && g_started && g_relc != g_tail && g_tail - g_head < SLOTS / 2) {   /* half the slots full: the device gives nothing back, wait for it */
        MMTIME mt;
        memset(&mt, 0, sizeof mt);
        mt.wType = TIME_SAMPLES;
        if (waveOutGetPosition(g_wave, &mt, sizeof mt) == MMSYSERR_NOERROR && mt.wType == TIME_SAMPLES) ahead = (int)((DWORD)g_frames_submitted - mt.u.sample);
    }
    while (g_relc != g_tail) {
        Slot *s = &g_slots[g_relc % SLOTS];
        if (!everything && (int)(g_relc - g_head) >= 0 && ahead + (int)(g_out * s->frames) >= (int)(g_lead * s->frames)) break;
        g_released[g_rel_tail++ % SLOTS] = s->guest;
        g_relc++;
        g_out++;
        g_total_released++;
        g_sec_released++;
        n++;
    }
    if (done && !everything && g_head == g_tail && g_started && g_heard && !g_empty_since) { g_underruns++; g_empty_since = now; }
    return n;
}

static DWORD WINAPI audio_thread(LPVOID arg) {
    (void)arg;
    LONGLONG next_report = now_ticks() + g_freq.QuadPart;
    unsigned seconds = 0;
    int every_second = getenv("WT_AUDIO_LOG") != NULL;
    unsigned acc_appended = 0, acc_released = 0, acc_peak = 0, acc_polls = 0, acc_empty = 0;
    for (;;) {
        WaitForSingleObject(g_wake, 2);
        EnterCriticalSection(&nnaudio_lock);
        int n = g_open ? collect_finished(0) : 0;
        uint64_t ev = g_event;
        LONGLONG now = now_ticks();
        int report = 0;
        unsigned queued = g_tail - g_head;
        if (now >= next_report) {
            next_report += g_freq.QuadPart;
            seconds++;
            if (g_sec_peak) g_nonsilent_seconds++;
            acc_appended += g_sec_appended; acc_released += g_sec_released; acc_polls += g_sec_polls; acc_empty += g_sec_empty;
            if (g_sec_peak > acc_peak) acc_peak = g_sec_peak;
            g_sec_appended = g_sec_released = g_sec_peak = g_sec_polls = g_sec_empty = 0;
            nnaudio_wav_update(g_rate);
            report = g_open && (every_second || seconds % 10 == 0);
        }
        LeaveCriticalSection(&nnaudio_lock);
        if (n && ev) os_signal_event(ev);
        if (report) {
            printf("nn::audio: t=%us appended %u released %u polls %u (empty %u) queued %u peak %u, total %llu buffers, %llu s with sound\n",
                   seconds, acc_appended, acc_released, acc_polls, acc_empty, queued, acc_peak, g_total_appended, g_nonsilent_seconds);
            fflush(stdout);
            acc_appended = acc_released = acc_peak = acc_polls = acc_empty = 0;
        }
    }
}

static void audio_InitializeAudioOutParameter(Ctx *c) {   /* (AudioOutParameter *): u32 sampleRate, u16 channelCount, u16 reserved */
    wr32(A0, 0);
    wr16(A0 + 4, 0);
    wr16(A0 + 6, 0);
}

static void audio_OpenDefaultAudioOut(Ctx *c) {       /* (AudioOut *, nn::os::SystemEvent *, const AudioOutParameter &) -> Result */
    unsigned want_rate = rd32(A2), want_channels = rd16(A2 + 4);
    EnterCriticalSection(&nnaudio_lock);
    g_event = A1;
    g_rate = want_rate ? (int)want_rate : 48000;
    const char *env = getenv("WT_AUDIO_CHANNELS");
    g_channels = want_channels == 6 && env && atoi(env) == 6 ? 6 : 2;
    g_head = g_tail = g_rel_head = g_rel_tail = g_relc = g_out = 0;
    g_frames_submitted = 0;
    g_started = 0;
    g_clock_due = 0;
    os_init_event(g_event, 1);
    g_wave = NULL;
    if (!getenv("WT_AUDIO_MUTE")) {
        WAVEFORMATEX f;
        memset(&f, 0, sizeof f);
        f.wFormatTag = WAVE_FORMAT_PCM;
        f.nChannels = 2;
        f.nSamplesPerSec = (DWORD)g_rate;
        f.wBitsPerSample = 16;
        f.nBlockAlign = 4;
        f.nAvgBytesPerSec = (DWORD)g_rate * 4;
#ifdef _WIN32
        {   /* the devices and the one Windows prefers: a game silent on one PC shows nothing else in the log */
            DWORD id = (DWORD)-1, flags = 0;
            UINT count = waveOutGetNumDevs();
            waveOutMessage((HWAVEOUT)(UINT_PTR)WAVE_MAPPER, 0x2015 /* DRVM_MAPPER_PREFERRED_GET (mmddk.h) */, (DWORD_PTR)&id, (DWORD_PTR)&flags);
            printf("nn::audio: %u output devices, Windows prefers %d:", count, (int)id);
            for (UINT i = 0; i < count && i < 16; i++) {
                WAVEOUTCAPSA caps;
                memset(&caps, 0, sizeof caps);
                waveOutGetDevCapsA(i, &caps, sizeof caps);
                printf(" %u \"%s\"", i, caps.szPname);
            }
            printf("\n");
        }
#endif
        MMRESULT r = waveOutOpen(&g_wave, WAVE_MAPPER, &f, (DWORD_PTR)g_wake, 0, CALLBACK_EVENT);
        if (r != MMSYSERR_NOERROR) { g_wave = NULL; printf("nn::audio: waveOutOpen failed (%u): no sound, buffers are released by the clock\n", (unsigned)r); }
        else {
            waveOutPause(g_wave);                     /* nothing plays before StartAudioOut */
            /* Test copies are silent: only the copy a person plays (cereza-game) is audible,
             * like the window rule in display.c. The device stays open, so timing is the same as with sound.
             * WT_VOLUME=<0..100> overrides either way. */
            char exe[MAX_PATH] = "";
            GetModuleFileNameA(NULL, exe, sizeof exe);
            const char *base = strrchr(exe, '\\') ? strrchr(exe, '\\') + 1 : exe, *vol = getenv("WT_VOLUME");
#ifndef _WIN32
            base = strrchr(exe, '/') ? strrchr(exe, '/') + 1 : exe;      /* Linux: cereza-game */
            int is_game = !strcmp(base, "cereza-game");
            int percent = vol ? atoi(vol) : (is_game ? 100 : 100);
#else
            int is_game = !_stricmp(base, "cereza-game.exe");
            int percent = vol ? atoi(vol) : (is_game ? 100 : 100);
#endif
            if (percent < 0) percent = 0;
            if (percent > 100) percent = 100;
            DWORD level = (DWORD)(0xffff * percent / 100);
            waveOutSetVolume(g_wave, level | level << 16);
            printf("nn::audio: host volume %d%%%s\n", percent, percent ? "" : " (test copy: silent; WT_VOLUME=<0..100> to change)");
        }
    }
    const char *wav = getenv("WT_WAV");
    if (wav) nnaudio_wav_open(wav, g_rate);
    g_tone_left = getenv("WT_AUDIO_TONE") ? g_rate / 512 : 0;
    g_open = 1;
    LeaveCriticalSection(&nnaudio_lock);
    printf("nn::audio: OpenDefaultAudioOut: game asks %u Hz, %u channels -> %d Hz, %d channels, 16-bit, %s\n",
           want_rate, want_channels, g_rate, g_channels, g_wave ? "waveOut device open" : "no host device");
    RET(0);
}

/* SDK 13's OpenDefaultAudioOut(AudioOut *, const AudioOutParameter &): no event (the game polls for released
 * buffers); the event the older form signals is a private one here. */
static uint8_t g_own_event[0x40];
static void audio_OpenDefaultAudioOut13(Ctx *c) { c->x[2] = c->x[1]; c->x[1] = (uint64_t)(uintptr_t)g_own_event; audio_OpenDefaultAudioOut(c); }
static void audio_GetAudioOutState(Ctx *c) { RET(g_started ? 0 : 1); }        /* AudioOutState: 0 started, 1 stopped */
static void audio_GetAudioOutChannelCount(Ctx *c) { RET(g_channels); }

static void audio_SetAudioOutBufferInfo(Ctx *c) {     /* (AudioOutBuffer *, void *data, size_t capacity, size_t dataSize) */
    wr64(A0 + BUF_NEXT, 0);
    wr64(A0 + BUF_DATA, A1);
    wr64(A0 + BUF_CAPACITY, A2);
    wr64(A0 + BUF_SIZE, A3);
    wr64(A0 + BUF_OFFSET, 0);
}

static void audio_GetAudioOutBufferDataPointer(Ctx *c) { RET(rd64(A0 + BUF_DATA)); }

static void audio_AppendAudioOutBuffer(Ctx *c) {      /* (AudioOut *, AudioOutBuffer *) -> bool */
    uint64_t buf = A1, data = rd64(buf + BUF_DATA), size = rd64(buf + BUF_SIZE);
    int ok = 0;
    EnterCriticalSection(&nnaudio_lock);
    if (g_open && g_tail - g_head < SLOTS && data && size) {
        Slot *s = &g_slots[g_tail % SLOTS];
        unsigned peak = 0;
        unsigned frames = nnaudio_convert(s, (const int16_t *)(uintptr_t)data, (size_t)size, g_channels, nnaudio_volume, &peak);
        s->guest = buf;
        s->frames = frames;
        s->prepared = 0;
        if (g_tone_left > 0) { g_tone_left--; peak = nnaudio_add_tone(s->pcm, frames, peak, g_rate); }
        if (peak && !g_heard) { g_heard = 1; printf("nn::audio: first buffer with sound (buffer %llu, peak %u)\n", g_total_appended, peak); }
        {   /* TEST ONLY, WT_AUDIO_HASH=<file> (round "four players"): one line per buffer the game hands to the device:
             * index, frames, peak, FNV-1a 64 of the game's own samples (before our stereo copy). Compares the mixer's output
             * of two builds (tests\p15_pcm_compare.py). One getenv at the first buffer; nothing without the variable. */
            static FILE *hf; static int tried;
            if (!tried) { const char *hp = getenv("WT_AUDIO_HASH"); tried = 1; if (hp && *hp) hf = fopen(hp, "w"); }
            if (hf) {
                uint64_t h = 0xcbf29ce484222325ULL;
                const uint8_t *pb = (const uint8_t *)(uintptr_t)data;
                for (uint64_t i = 0; i < size; i++) { h ^= pb[i]; h *= 0x100000001b3ULL; }
                fprintf(hf, "%llu %u %u %016llx\n", g_total_appended, frames, peak, (unsigned long long)h);
                if ((g_total_appended & 63) == 0) fflush(hf);
            }
        }
        nnaudio_wav_append(s->pcm, frames, g_rate);
        if (g_wave) {
            if (g_started && g_heard && g_frames_submitted) {
                MMTIME mt;
                memset(&mt, 0, sizeof mt);
                mt.wType = TIME_SAMPLES;
                if (waveOutGetPosition(g_wave, &mt, sizeof mt) == MMSYSERR_NOERROR && mt.wType == TIME_SAMPLES && (unsigned long long)mt.u.sample >= g_frames_submitted) g_starved++;
            }
            g_frames_submitted += frames;
            memset(&s->hdr, 0, sizeof s->hdr);
            s->hdr.lpData = (LPSTR)s->pcm;
            s->hdr.dwBufferLength = frames * 4;
            MMRESULT wr = waveOutPrepareHeader(g_wave, &s->hdr, sizeof s->hdr);
            if (wr == MMSYSERR_NOERROR) {
                if ((wr = waveOutWrite(g_wave, &s->hdr, sizeof s->hdr)) == MMSYSERR_NOERROR) s->prepared = 1;
                else waveOutUnprepareHeader(g_wave, &s->hdr, sizeof s->hdr);
            }
            static int write_failed;                  /* once: an open device that takes no buffers is silent too */
            if (wr != MMSYSERR_NOERROR && !write_failed) { write_failed = 1; printf("nn::audio: the device refused buffer %llu (%u): no sound for it, released by the clock\n", g_total_appended, (unsigned)wr); }
        }
        if (!s->prepared) {                           /* clock-driven: one buffer after the other in real time */
            LONGLONG now = now_ticks();
            if (g_clock_due < now) g_clock_due = now;
            g_clock_due += (LONGLONG)frames * g_freq.QuadPart / g_rate;
            s->due = g_clock_due;
        }
        g_tail++;
        if (g_out) g_out--;
        if (g_empty_since) {
            unsigned long long gap = (unsigned long long)(now_ticks() - g_empty_since);
            g_underrun_ticks += gap; if (gap > g_underrun_longest) g_underrun_longest = gap;
            g_empty_since = 0;
            static int lead_max = -1;
            if (lead_max < 0) { const char *e = getenv("WT_AUDIO_LEAD"); lead_max = e ? atoi(e) : 16; }
            if (g_wave && gap * 100 < (unsigned long long)g_freq.QuadPart && (int)g_lead < lead_max) {   /* answered within 10 ms: the game was on time */
                g_lead = g_lead ? g_lead + 2 : 6;
                printf("nn::audio: the device played everything it had while the game was on time (underrun %llu): host lead now %u buffers\n", g_underruns, g_lead);
            }
        }
        if (g_tail - g_head > g_queue_max) g_queue_max = g_tail - g_head;
        g_total_appended++;
        g_sec_appended++;
        if (peak > g_sec_peak) g_sec_peak = peak;
        ok = 1;
    } else {
        g_total_dropped++;
    }
    LeaveCriticalSection(&nnaudio_lock);
    RET(ok);
}

/* End-of-run line (hostrt.c report_and_exit): what the output path did in this run. */
void audio_report(FILE *out) {
    if (!g_total_appended) return;
    double f = g_freq.QuadPart ? (double)g_freq.QuadPart : 1.0;
    fprintf(out, "nn::audio: %d Hz, %d channels granted, 16-bit; %llu buffers appended, %llu released, %llu refused; deepest queue %u buffers; "
                 "underruns (device ran dry while started, after the first sound): %llu, %.1f ms in all, longest %.1f ms; host lead %u buffers; %llu s with sound\n",
            g_rate, g_channels, g_total_appended, g_total_released, g_total_dropped, g_queue_max,
            g_underruns, (double)g_underrun_ticks * 1000.0 / f, (double)g_underrun_longest * 1000.0 / f, g_lead, g_nonsilent_seconds);
    fprintf(out, "nn::audio: appends that found the device's own play position at the end of everything submitted (the output had no samples left): %llu of %llu\n", g_starved, g_total_appended);
}

static void audio_StartAudioOut(Ctx *c) {             /* (AudioOut *) -> Result */
    EnterCriticalSection(&nnaudio_lock);
    if (g_open && !g_started) {
        g_started = 1;
        g_clock_due = now_ticks();                    /* clock-driven buffers queued before the start begin now */
        for (unsigned i = g_head; i != g_tail; i++) {
            Slot *s = &g_slots[i % SLOTS];
            g_clock_due += (LONGLONG)s->frames * g_freq.QuadPart / g_rate;
            s->due = g_clock_due;
        }
        if (g_wave) waveOutRestart(g_wave);
    }
    LeaveCriticalSection(&nnaudio_lock);
    printf("nn::audio: StartAudioOut (%llu buffers queued)\n", g_total_appended - g_total_released);
    RET(0);
}

static void audio_GetReleasedAudioOutBuffer(Ctx *c) { /* (AudioOut *) -> AudioOutBuffer * or null */
    uint64_t r = 0;
    EnterCriticalSection(&nnaudio_lock);
    if (g_open) collect_finished(0);
    if (g_rel_head != g_rel_tail) r = g_released[g_rel_head++ % SLOTS];
    g_sec_polls++;
    if (!r) g_sec_empty++;
    LeaveCriticalSection(&nnaudio_lock);
    RET(r);
}

static void audio_StopAudioOut(Ctx *c) {              /* (AudioOut *): everything queued becomes released */
    EnterCriticalSection(&nnaudio_lock);
    HWAVEOUT w = g_wave;
    LeaveCriticalSection(&nnaudio_lock);
    if (w) waveOutReset(w);                           /* marks every queued header as done */
    g_frames_submitted = 0;                           /* waveOutReset also sets the device position back to 0 */
    EnterCriticalSection(&nnaudio_lock);
    if (g_open) collect_finished(1);
    g_started = 0;
    if (g_wave) waveOutPause(g_wave);
    uint64_t ev = g_event;
    LeaveCriticalSection(&nnaudio_lock);
    if (ev) os_signal_event(ev);
    printf("nn::audio: StopAudioOut\n");
}

static void audio_CloseAudioOut(Ctx *c) {             /* (AudioOut *) */
    EnterCriticalSection(&nnaudio_lock);
    HWAVEOUT w = g_wave;
    LeaveCriticalSection(&nnaudio_lock);
    if (w) waveOutReset(w);
    EnterCriticalSection(&nnaudio_lock);
    if (g_open) collect_finished(1);
    g_open = g_started = 0;
    g_wave = NULL;
    g_event = 0;
    nnaudio_wav_update(g_rate);
    LeaveCriticalSection(&nnaudio_lock);
    if (w) waveOutClose(w);
    printf("nn::audio: CloseAudioOut (%llu buffers appended, %llu released)\n", g_total_appended, g_total_released);
}

void nnaudio_out_init(void) {
    InitializeCriticalSection(&nnaudio_lock);
    QueryPerformanceFrequency(&g_freq);
    g_wake = CreateEventA(NULL, FALSE, FALSE, NULL);
    CreateThread(NULL, 0, audio_thread, NULL, 0, NULL);
}

#define AU(n) "_ZN2nn5audio" n
static const ImportDef out_imports[] = {
    {AU("27InitializeAudioOutParameterEPNS0_17AudioOutParameterE"), audio_InitializeAudioOutParameter},
    {AU("19OpenDefaultAudioOutEPNS0_8AudioOutERKNS0_17AudioOutParameterE"), audio_OpenDefaultAudioOut13},
    {AU("16GetAudioOutStateEPKNS0_8AudioOutE"), audio_GetAudioOutState},
    {AU("23GetAudioOutChannelCountEPKNS0_8AudioOutE"), audio_GetAudioOutChannelCount},
    {AU("21SetAudioOutBufferInfoEPNS0_14AudioOutBufferEPvmm"), audio_SetAudioOutBufferInfo},
    {AU("28GetAudioOutBufferDataPointerEPKNS0_14AudioOutBufferE"), audio_GetAudioOutBufferDataPointer},
    {AU("20AppendAudioOutBufferEPNS0_8AudioOutEPNS0_14AudioOutBufferE"), audio_AppendAudioOutBuffer},
    {AU("13StartAudioOutEPNS0_8AudioOutE"), audio_StartAudioOut},
    {AU("25GetReleasedAudioOutBufferEPNS0_8AudioOutE"), audio_GetReleasedAudioOutBuffer},
    {AU("12StopAudioOutEPNS0_8AudioOutE"), audio_StopAudioOut},
    {AU("13CloseAudioOutEPNS0_8AudioOutE"), audio_CloseAudioOut},
};

void nnaudio_register_out_imports(void) {
    register_imports(out_imports, (int)(sizeof out_imports / sizeof out_imports[0]));
}
