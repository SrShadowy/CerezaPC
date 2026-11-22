/* CerezaPC nn::movie orchestrator and entrypoint
 * Linux First: Pure POSIX / FFmpeg video subsystem, zero <windows.h> leakage.
 * Budget: <= 300 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime.h"
#include "hostrt.h"
#include "os_sync.h"
#include "nnmovie_internal.h"

void input_mark(const char *what);

/* ---------------------------------------------------------------- Forward Extractor methods */
void ext_dtor(Ctx *c);
void ext_deleting_dtor(Ctx *c);
void ext_SetDataSource_reader(Ctx *c);
void ext_SetDataSource_path(Ctx *c);
void ext_SetDataSource_mem(Ctx *c);
void ext_GetTrackCount(Ctx *c);
void ext_GetTrackConfiguration(Ctx *c);
void ext_SelectTrack(Ctx *c);
void ext_UnselectTrack(Ctx *c);
void ext_SeekTo(Ctx *c);
void ext_GetTrackIndexForAvailableData(Ctx *c);
void ext_Read(Ctx *c);
void ext_Advance(Ctx *c);
void ext_GetSampleTime(Ctx *c);
void ext_GetSampleMetaData(Ctx *c);
void ext_GetBufferedRange(Ctx *c);

/* ---------------------------------------------------------------- Forward Buffer / MediaData */
void buf_ctor(Ctx *c);
void buf_ctor_data(Ctx *c);
void buf_dtor(Ctx *c);
void buf_SetRange(Ctx *c);
void buf_Size(Ctx *c);
void buf_Offset(Ctx *c);

void mdata_ctor(Ctx *c);
void mdata_dtor(Ctx *c);
void mdata_Clear(Ctx *c);
void mdata_FindInt32(Ctx *c);
void mdata_FindInt64(Ctx *c);
void mdata_FindString(Ctx *c);

/* ---------------------------------------------------------------- vtables and constructors */
static uint64_t g_ext_vtable[20];
static uint64_t g_dec_vtable[20];
static os_mutex_t g_init_lock = OS_MUTEX_INITIALIZER;

typedef struct {
    const char *name;
    ImportFn fn;
} Slot_;

static void build_vtables(void) {
    static const Slot_ ext_slots[] = {
        {"movie::Extractor::~Extractor", ext_dtor},
        {"movie::Extractor::~Extractor(delete)", ext_deleting_dtor},
        {"movie::Extractor::SetDataSource(path)", ext_SetDataSource_path},
        {"movie::Extractor::SetDataSource(memory)", ext_SetDataSource_mem},
        {"movie::Extractor::GetTrackCount", ext_GetTrackCount},
        {"movie::Extractor::GetTrackConfiguration", ext_GetTrackConfiguration},
        {"movie::Extractor::SelectTrack", ext_SelectTrack},
        {"movie::Extractor::UnselectTrack", ext_UnselectTrack},
        {"movie::Extractor::SeekTo", ext_SeekTo},
        {"movie::Extractor::GetTrackIndexForAvailableData", ext_GetTrackIndexForAvailableData},
        {"movie::Extractor::Read", ext_Read},
        {"movie::Extractor::Advance", ext_Advance},
        {"movie::Extractor::GetSampleTime", ext_GetSampleTime},
        {"movie::Extractor::GetSampleMetaData", ext_GetSampleMetaData},
        {"movie::Extractor::GetBufferedRange", ext_GetBufferedRange},
        {"movie::Extractor::SetDataSource(reader)", ext_SetDataSource_reader},
    };
    static const Slot_ dec_slots[] = {
        {"movie::Decoder::~Decoder", dec_dtor},
        {"movie::Decoder::~Decoder(delete)", dec_deleting_dtor},
        {"movie::Decoder::Configure", dec_Configure},
        {"movie::Decoder::RegisterClientEvents", dec_RegisterClientEvents},
        {"movie::Decoder::GetOutputFormat", dec_GetOutputFormat},
        {"movie::Decoder::Start", dec_Start},
        {"movie::Decoder::Stop", dec_Stop},
        {"movie::Decoder::Reset", dec_Reset},
        {"movie::Decoder::Flush", dec_Flush},
        {"movie::Decoder::AcquireInputBufferIndex", dec_AcquireInputBufferIndex},
        {"movie::Decoder::GetInputBuffer", dec_GetInputBuffer},
        {"movie::Decoder::SendInputBufferForDecode", dec_SendInputBufferForDecode},
        {"movie::Decoder::AcquireOutputBufferIndex", dec_AcquireOutputBufferIndex},
        {"movie::Decoder::GetOutputBuffer", dec_GetOutputBuffer},
        {"movie::Decoder::GetOutputBufferSize", dec_GetOutputBufferSize},
        {"movie::Decoder::ReleaseOutputBufferIndex", dec_ReleaseOutputBufferIndex},
        {"movie::Decoder::GetLastError", dec_GetLastError},
        {"movie::Decoder::GetOutputBuffer(format)", dec_GetOutputBufferWithFormat},
        {"movie::Decoder::GetOutputBufferFormat", dec_GetOutputBufferFormat},
    };

    os_mutex_lock(&g_init_lock);
    if (!g_ext_vtable[0]) {
        for (unsigned i = 0; i < sizeof(ext_slots) / sizeof(ext_slots[0]); i++) {
            g_ext_vtable[i] = hostfn_address(ext_slots[i].name, ext_slots[i].fn);
        }
        for (unsigned i = 0; i < sizeof(dec_slots) / sizeof(dec_slots[0]); i++) {
            g_dec_vtable[i] = hostfn_address(dec_slots[i].name, dec_slots[i].fn);
        }
    }
    os_mutex_unlock(&g_init_lock);
}

static void extractor_ctor(Ctx *c) {
    build_vtables();
    Ext *e = calloc(1, sizeof(*e));
    os_mutex_init(&e->cs);
    wr64(A0, (uint64_t)(uintptr_t)g_ext_vtable);
    wr64(A0 + 8, (uint64_t)(uintptr_t)e);
    input_mark("movie");
    const char *cont = (A1 == 1) ? "mp4" : (A1 == 2) ? "mkv" : (A1 == 3) ? "webm" : "?";
    printf("movie: Extractor created (container type %u: %s) on FFmpeg\n", (unsigned)A1, cont);
}

static void decoder_ctor(Ctx *c) {
    build_vtables();
    Dec *d = dec_create((int)A1, (int)A2, (int)A3, (int)A4, (uint64_t)(uintptr_t)g_dec_vtable);
    wr64(A0, (uint64_t)(uintptr_t)g_dec_vtable);
    wr64(A0 + 8, (uint64_t)(uintptr_t)d);
}

/* ---------------------------------------------------------------- free functions */
static void movie_SetAllocator(Ctx *c) {
    g_movie_alloc_fn = A0;
    g_movie_free_fn = A1;
    g_movie_alloc_user = A3;
    printf("movie: SetAllocator(alloc %llx, free %llx, realloc %llx, user %llx)\n",
           (unsigned long long)A0, (unsigned long long)A1, (unsigned long long)A2, (unsigned long long)A3);
}

static void movie_SetCoreMask(Ctx *c) {
    (void)c;
}

static int g_thread_priority;
static void movie_SetThreadPriority(Ctx *c) {
    g_thread_priority = (int)A0;
}

static void movie_GetThreadPriority(Ctx *c) {
    RET(g_thread_priority);
}

/* ---------------------------------------------------------------- registration */
static const ImportDef movie_mf_imports[] = {
    {"_ZN5movie9ExtractorC1ENS_13ContainerTypeENS_9CacheSizeE", extractor_ctor},
    {"_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi", decoder_ctor},
    {"_ZN5movie12SetAllocatorEPFPvmmS0_EPFvS0_S0_EPFS0_S0_mS0_ES0_", movie_SetAllocator},
    {"_ZN5movie11SetCoreMaskEm", movie_SetCoreMask},
    {"_ZN5movie17SetThreadPriorityEi", movie_SetThreadPriority},
    {"_ZN5movie17GetThreadPriorityEv", movie_GetThreadPriority},
    {"_ZN5movie6BufferC1Ev", buf_ctor},
    {"_ZN5movie6BufferC1EPvm", buf_ctor_data},
    {"_ZN5movie6BufferD1Ev", buf_dtor},
    {"_ZN5movie6Buffer8SetRangeEii", buf_SetRange},
    {"_ZNK5movie6Buffer4SizeEv", buf_Size},
    {"_ZNK5movie6Buffer6OffsetEv", buf_Offset},
    {"_ZN5movie9MediaDataC1Ev", mdata_ctor},
    {"_ZN5movie9MediaDataD1Ev", mdata_dtor},
    {"_ZN5movie9MediaData5ClearEv", mdata_Clear},
    {"_ZNK5movie9MediaData9FindInt32EPKcPi", mdata_FindInt32},
    {"_ZNK5movie9MediaData9FindInt64EPKcPl", mdata_FindInt64},
    {"_ZNK5movie9MediaData10FindStringEPKcPS2_", mdata_FindString},
};

void register_movie_mf_imports(void) {
    const char *env = getenv("WT_MOVIE");
    if (env && atoi(env) == 0) {
        printf("movie: WT_MOVIE=0, keeping the failing placeholder\n");
        return;
    }
    g_movie_log = getenv("WT_MOVIE_LOG") != NULL;
    register_imports(movie_mf_imports, (int)(sizeof(movie_mf_imports) / sizeof(movie_mf_imports[0])));
}
