/*
 * CerezaPC NVN OpenGL Backend — Guest Object Storage & Mapping
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---------------------------------------------------------------- guest objects
 * Small state objects and builders keep their contents in the guest's own memory (the game copies them
 * around freely); textures, programs, command buffers, pools and windows keep a pointer to a host struct
 * at +0 and a tag at +8. Host structs of textures and programs are never freed (recorded command lists
 * and pool entries may still name them); they are only marked dead. */
static void *hobj(uint64_t g, uint32_t kind) { return g && rd32(g + 8) == kind ? P(rd64(g)) : NULL; }
static void *hnew(uint64_t g, uint32_t kind, size_t size) {
    void *p = calloc(1, size);
    wr64(g, (uint64_t)(uintptr_t)p);
    wr32(g + 8, kind);
    return p;
}

/* SamplerParams, View, TexBuilder, TexObj, EView, VNode, Tex, TexPoolEnt, TexPool, SamplerPool, Stage, Prog, Cmd, CmdBuf, Window:
 * nvn_front.h (seam step S1) */

static SRWLOCK g_pool_lock = SRWLOCK_INIT;
static Tex *volatile g_all_tex;            /* every texture, newest first (never unlinked: host records of textures are not freed) */
static volatile LONG g_tex_dead_gen;       /* textures finalized so far (nvn_gl_memory_written's index) */
void nvn_label_set(uint64_t obj, const char *text);
const char *nvn_label_get(uint64_t obj);
void nvn_label_drop(uint64_t obj);
static int g_origin_mode = 1, g_depth_mode = 1;        /* what the game asks for; applied by the render thread */

