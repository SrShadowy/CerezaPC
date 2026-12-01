/* nn::codec::HardwareOpusDecoder: the game imports only the constructor; the object's virtual table (built here, slot
 * by slot) does the rest, on libopus loaded at run time (WT_OPUS_DLL), silence without it. Layout: nnaudio.c.
 * Contract: nnaudio_internal.h. */
#include "nnaudio_internal.h"

#define OPUS_SLOTS 10                                 /* [sdk] _ZTVN2nn5codec19HardwareOpusDecoderE has exactly 10 entries (0x00..0x48) */
#define OPUS_HEADER 8
#define OPUS_MAX_FRAMES 5760                          /* 120 ms at 48 kHz, the longest Opus packet */
#define OBJ_VTABLE 0x00
#define OBJ_STATE 0x08                                /* our decoder state (inside the game's work buffer) */
#define OBJ_RATE 0x10
#define OBJ_CHANNELS 0x14

static uint64_t g_opus_vtable[OPUS_SLOTS];
static char g_opus_names[OPUS_SLOTS][48];
static unsigned char g_opus_seen[OPUS_SLOTS];
static HMODULE g_opus_dll;
static int g_opus_tried;
static int (*p_opus_decoder_get_size)(int channels);
static int (*p_opus_decoder_init)(void *st, int rate, int channels);
static int (*p_opus_decode)(void *st, const unsigned char *data, int len, int16_t *pcm, int frame_size, int fec);
static volatile LONG64 g_opus_packets, g_opus_errors, g_opus_frames;

static void opus_load(void) {
    if (g_opus_tried) return;
    g_opus_tried = 1;
    const char *env = getenv("WT_OPUS_DLL");
    const char *const tries[] = {
        env,
        "libopus.so.0",
        "libopus.so",
        "libopus-0.dll",
        "opus.dll",
        "C:\\msys64\\ucrt64\\bin\\libopus-0.dll",
        "C:\\msys64\\mingw64\\bin\\libopus-0.dll",
        "C:\\msys64\\clang64\\bin\\libopus-0.dll"
    };
    const char *used = NULL;
    for (unsigned i = 0; i < sizeof tries / sizeof tries[0] && !g_opus_dll; i++) {
        if (!tries[i]) continue;
        g_opus_dll = LoadLibraryExA(tries[i], NULL, strchr(tries[i], '\\') ? LOAD_WITH_ALTERED_SEARCH_PATH : 0);
        used = tries[i];
    }
    if (g_opus_dll) {
        p_opus_decoder_get_size = (int (*)(int))GetProcAddress(g_opus_dll, "opus_decoder_get_size");
        p_opus_decoder_init = (int (*)(void *, int, int))GetProcAddress(g_opus_dll, "opus_decoder_init");
        p_opus_decode = (int (*)(void *, const unsigned char *, int, int16_t *, int, int))GetProcAddress(g_opus_dll, "opus_decode");
        if (!p_opus_decoder_get_size || !p_opus_decoder_init || !p_opus_decode) g_opus_dll = NULL;
    }
    printf("nn::codec: libopus %s%s\n", g_opus_dll ? "loaded from " : "NOT FOUND: Opus streams will be silent (set WT_OPUS_DLL)", g_opus_dll ? used : "");
}

static uint32_t be32(uint64_t a) { uint32_t v = rd32(a); return (v >> 24) | ((v >> 8) & 0xff00) | ((v << 8) & 0xff0000) | (v << 24); }

static void opus_destructor(Ctx *c) { wr64(A0 + OBJ_STATE, 0); }

static void opus_GetWorkBufferSize(Ctx *c) {          /* (this, int sampleRate, int channelCount) -> size_t */
    opus_load();
    int channels = (int)A2 == 1 ? 1 : 2;
    size_t size = g_opus_dll ? (size_t)p_opus_decoder_get_size(channels) : 0;
    RET((size + 0x1fff) & ~(size_t)0xfff);
}

static void opus_Initialize(Ctx *c) {                 /* (this, int sampleRate, int channelCount, void *buffer, size_t size) -> 0 ok */
    uint64_t self = A0, buffer = A3;
    int rate = (int)A1, channels = (int)A2, ok = 0;
    opus_load();
    wr32(self + OBJ_RATE, (uint32_t)rate);
    wr32(self + OBJ_CHANNELS, (uint32_t)channels);
    wr64(self + OBJ_STATE, 0);
    if (g_opus_dll && buffer && (channels == 1 || channels == 2) && (size_t)p_opus_decoder_get_size(channels) <= A4) {
        ok = p_opus_decoder_init((void *)(uintptr_t)buffer, rate, channels) == 0;
        if (ok) wr64(self + OBJ_STATE, buffer);
    }
    printf("nn::codec: HardwareOpusDecoder::Initialize(%d Hz, %d channels, work buffer %llu bytes): %s\n", rate, channels,
           (unsigned long long)A4, ok ? "libopus decoder ready" : "no decoder, output will be silence");
    RET(0);
}

static void opus_Finalize(Ctx *c) { wr64(A0 + OBJ_STATE, 0); wr32(A0 + OBJ_RATE, 0); wr32(A0 + OBJ_CHANNELS, 0); }

static void opus_DecodeInterleaved(Ctx *c) {          /* (this, size_t *consumed, int *sampleCount, int16_t *out, size_t outBytes, const void *in, size_t inBytes) */
    uint64_t self = A0, in = A5, in_size = A6;
    int16_t *out = (int16_t *)(uintptr_t)A3;
    int channels = (int)rd32(self + OBJ_CHANNELS), rate = (int)rd32(self + OBJ_RATE);
    if (channels != 1) channels = 2;
    int room = (int)(A4 / (2u * (unsigned)channels));  /* frames that fit in the output */
    if (in_size < OPUS_HEADER) { InterlockedIncrement64(&g_opus_errors); RET(6); return; }      /* any non-zero value: the game only tests for 0 */
    uint32_t len = be32(in);
    if ((uint64_t)len + OPUS_HEADER > in_size) { InterlockedIncrement64(&g_opus_errors); RET(6); return; }
    void *st = (void *)(uintptr_t)rd64(self + OBJ_STATE);
    int frames;
    if (st) {
        frames = p_opus_decode(st, (const unsigned char *)(uintptr_t)(in + OPUS_HEADER), (int)len, out, room > OPUS_MAX_FRAMES ? OPUS_MAX_FRAMES : room, 0);
        if (frames < 0) {
            if (InterlockedIncrement64(&g_opus_errors) <= 5) printf("nn::codec: opus_decode error %d (packet of %u bytes, input %llu bytes)\n", frames, len, (unsigned long long)in_size);
            RET(6);
            return;
        }
    } else {
        frames = rate / 50;                           /* a 20 ms packet of silence */
        if (frames > room) frames = room;
        memset(out, 0, (size_t)frames * 2 * (unsigned)channels);
    }
    wr64(A1, (uint64_t)len + OPUS_HEADER);
    wr32(A2, (uint32_t)frames);
    InterlockedAdd64(&g_opus_frames, frames);
    LONG64 n = InterlockedIncrement64(&g_opus_packets);
    if (n == 1 || n % 5000 == 0)
        printf("nn::codec: %lld Opus packets decoded (%lld frames, %lld errors); last: %u bytes -> %d frames\n",
               (long long)n, (long long)g_opus_frames, (long long)g_opus_errors, len, frames);
    RET(0);
}

/* The four remaining virtual functions of the real class ([sdk] vtable: +0x18 IsInitialized, +0x30 GetSampleRate,
 * +0x38 GetChannelCount, +0x40 Reset) and the deleting destructor (+0x08). */
static void opus_IsInitialized(Ctx *c) { RET(rd32(A0 + OBJ_RATE) != 0); }       /* Initialize stores the rate, Finalize clears it */
static void opus_GetSampleRate(Ctx *c) { RET(rd32(A0 + OBJ_RATE)); }
static void opus_GetChannelCount(Ctx *c) { RET(rd32(A0 + OBJ_CHANNELS)); }
static void opus_Reset(Ctx *c) {                      /* back to the state right after Initialize: the decoder's history is dropped */
    void *st = (void *)(uintptr_t)rd64(A0 + OBJ_STATE);
    int channels = (int)rd32(A0 + OBJ_CHANNELS) == 1 ? 1 : 2;
    if (st && p_opus_decoder_init) p_opus_decoder_init(st, (int)rd32(A0 + OBJ_RATE), channels);
}
static void opus_deleting_destructor(Ctx *c) {        /* ~HardwareOpusDecoder() then operator delete(this): the game's own operator delete */
    uint64_t self = A0, del = 0;
    wr64(self + OBJ_STATE, 0);
    for (int i = 0; i < dyn_sym_count && !del; i++)
        if (dyn_syms[i].defined && strcmp(dyn_syms[i].name, "_ZdlPv") == 0) del = GUEST_BASE + dyn_syms[i].value;
    if (!del) guest_trap("HardwareOpusDecoder deleting destructor: the game's operator delete was not found", c->x[30] - 4);
    c->x[0] = self;
    call_guest(c, del);
}
static void opus_unknown(Ctx *c) {                    /* a virtual function the game was not seen to call */
    const char *name = hostfn_current_name();
    for (int i = 0; i < OPUS_SLOTS; i++)
        if (name == g_opus_names[i] && !g_opus_seen[i]) {
            g_opus_seen[i] = 1;
            printf("nn::codec: %s called (x1=%llx x2=%llx x3=%llx) -> 0\n", name, (unsigned long long)A1, (unsigned long long)A2, (unsigned long long)A3);
        }
    RET(0);
}

static void opus_constructor(Ctx *c) {                /* HardwareOpusDecoder(int option) */
    EnterCriticalSection(&nnaudio_lock);
    if (!g_opus_vtable[0]) {
        for (int i = 0; i < OPUS_SLOTS; i++) {
            ImportFn fn = opus_unknown;
            const char *what = NULL;
            switch (i * 8) {
            case 0x00: fn = opus_destructor; what = "destructor"; break;
            case 0x08: fn = opus_deleting_destructor; what = "deleting destructor"; break;
            case 0x18: fn = opus_IsInitialized; what = "IsInitialized"; break;
            case 0x30: fn = opus_GetSampleRate; what = "GetSampleRate"; break;
            case 0x38: fn = opus_GetChannelCount; what = "GetChannelCount"; break;
            case 0x40: fn = opus_Reset; what = "Reset"; break;
            case 0x10: fn = opus_GetWorkBufferSize; what = "GetWorkBufferSize"; break;
            case 0x20: fn = opus_Initialize; what = "Initialize"; break;
            case 0x28: fn = opus_Finalize; what = "Finalize"; break;
            case 0x48: fn = opus_DecodeInterleaved; what = "DecodeInterleaved"; break;
            }
            if (what) snprintf(g_opus_names[i], sizeof g_opus_names[i], "HardwareOpusDecoder::%s", what);
            else snprintf(g_opus_names[i], sizeof g_opus_names[i], "HardwareOpusDecoder vtable+0x%x", i * 8);
            g_opus_vtable[i] = hostfn_address(g_opus_names[i], fn);
        }
    }
    LeaveCriticalSection(&nnaudio_lock);
    wr64(A0 + OBJ_VTABLE, (uint64_t)(uintptr_t)g_opus_vtable);
    wr64(A0 + OBJ_STATE, 0);
    wr64(A0 + OBJ_RATE, 0);
}

static const ImportDef opus_imports[] = {
    {"_ZN2nn5codec19HardwareOpusDecoderC1Ei", opus_constructor},
};

void nncodec_register_opus_imports(void) {
    register_imports(opus_imports, (int)(sizeof opus_imports / sizeof opus_imports[0]));
}
