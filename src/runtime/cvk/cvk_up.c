/*
 * CerezaPC cvk — guest texels -> Vulkan images.
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * cvk_tex_sync uploads a texture when its image does not hold the current texels: never filled, or a page written
 * since (cvk_watch.c). Each level of each layer is deswizzled (tex_deswizzle_level) straight into a staging ring;
 * ASTC is decoded to RGBA8 (cvk_fmt.c makes ASTC textures RGBA8) on the GPU (cvk_astc.c), or with CVK_ASTC_CPU=1
 * on the CPU, a large level over several threads.
 * The ring is reused once the submit that read it has finished (the submits wait for the GPU: cvk_exec.c), so
 * cvk_up_reset runs after each wait.
 * Not uploaded (counted per format): depth / stencil and multisample textures (only the GPU draws them), and
 * 3-component 8/16/32-bit formats (their Vulkan format has 4).
 */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cvk_internal.h"
#include "os_proc.h"                /* os_cpu_count: sysconf no Linux, GetActiveProcessorCount no PE */

void prompts_cz_upload(uint64_t addr, const TexLayout *L);   /* prompts_cz.c: the button strip, painted before its upload */

#define CVK_RING_BYTES (64ull << 20)
#define CVK_SPILLS 1024             /* one-off buffers for what does not fit in the ring, per submit (loading bursts) */

typedef struct {
    VkBuffer buf;
    VkDeviceMemory mem;
    uint8_t *map;
    VkDeviceSize cap, used;
} Stage;

typedef struct {
    Stage ring, spill[CVK_SPILLS];
    int nspill;
} UpSlot;

static UpSlot g_slot[CVK_EXEC_SLOTS];
static int g_uslot;
static uint8_t *g_tmp;              /* ASTC: the deswizzled blocks before decoding */
static size_t g_tmp_cap;
static long g_uploads, g_levels, g_bytes, g_out_of_bounds, g_no_stage, g_scaled_writes;
static long g_skipped[TEX_FMT_COUNT];
static long g_reuploads, g_reup_bytes;
static double g_ms_deswizzle, g_ms_decode;      /* the CPU cost of the uploads, in the report */

static int stage_make(Stage *s, VkDeviceSize cap) {
    memset(s, 0, sizeof *s);
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = cap,
                             .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
    if (vkCreateBuffer(g_cvk.dev, &bi, NULL, &s->buf) != VK_SUCCESS) return 0;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(g_cvk.dev, s->buf, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size,
                               .memoryTypeIndex = cvk_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
    void *p = NULL;
    if (vkAllocateMemory(g_cvk.dev, &ai, NULL, &s->mem) != VK_SUCCESS) {
        vkDestroyBuffer(g_cvk.dev, s->buf, NULL);
        s->buf = VK_NULL_HANDLE;
        return 0;
    }
    vkBindBufferMemory(g_cvk.dev, s->buf, s->mem, 0);
    vkMapMemory(g_cvk.dev, s->mem, 0, VK_WHOLE_SIZE, 0, &p);
    s->map = p;
    s->cap = cap;
    return p != NULL;
}

static void stage_free(Stage *s) {
    if (s->mem) vkFreeMemory(g_cvk.dev, s->mem, NULL);
    if (s->buf) vkDestroyBuffer(g_cvk.dev, s->buf, NULL);
    memset(s, 0, sizeof *s);
}

static uint8_t *stage_alloc(VkDeviceSize n, VkBuffer *buf, VkDeviceSize *off) {
    UpSlot *u = &g_slot[g_uslot];
    VkDeviceSize need = (n + 15u) & ~(VkDeviceSize)15u;   /* offsets stay a multiple of every block size (8, 16) */
    if (!u->ring.buf && !stage_make(&u->ring, CVK_RING_BYTES)) return NULL;
    if (u->ring.used + need <= u->ring.cap) {
        *buf = u->ring.buf;
        *off = u->ring.used;
        u->ring.used += need;
        return u->ring.map + *off;
    }
    if (u->nspill == CVK_SPILLS || !stage_make(&u->spill[u->nspill], need)) return NULL;
    Stage *s = &u->spill[u->nspill++];
    *buf = s->buf;
    *off = 0;
    return s->map;
}

void cvk_up_slot(int slot) {
    g_uslot = slot >= 0 && slot < CVK_EXEC_SLOTS ? slot : 0;
    cvk_astc_slot(g_uslot);
}

void cvk_up_reset_slot(int slot) {
    if (slot < 0 || slot >= CVK_EXEC_SLOTS) return;
    cvk_astc_reset_slot(slot);
    UpSlot *u = &g_slot[slot];
    u->ring.used = 0;
    for (int i = 0; i < u->nspill; i++) stage_free(&u->spill[i]);
    u->nspill = 0;
}

void cvk_up_reset(void) {
    cvk_up_reset_slot(g_uslot);
}

static uint8_t *scratch(size_t n) {
    if (n <= g_tmp_cap) return g_tmp;
    uint8_t *p = realloc(g_tmp, n);
    if (!p) return NULL;
    g_tmp = p;
    g_tmp_cap = n;
    return p;
}

/* ---- ASTC decode split over threads. A level is cut in strips of CVK_DEC_ROWS block rows; the decode threads and the
 * submitting thread take strips until none is left (the frame waits for the level anyway, so they all work on it).
 * Measured on the first level of the game: 1.6 s of decoding on the submitting thread, up to 0.5 s in one frame. */
#define CVK_DEC_MAX_THREADS 16
#define CVK_DEC_ROWS 4
#define CVK_DEC_MIN_PIXELS (128 * 128)           /* smaller levels decode inline: waking the threads costs more */

static struct {
    pthread_mutex_t lock;
    pthread_cond_t work, done;
    int threads;
    uint64_t gen;
    int fmt, w, h, bh, chunks;
    size_t row_in;                               /* bytes of one row of blocks */
    const uint8_t *src;
    uint8_t *dst;
    int next, finished;                          /* atomics: the next strip to take, strips done */
} g_dec = {.lock = PTHREAD_MUTEX_INITIALIZER, .work = PTHREAD_COND_INITIALIZER, .done = PTHREAD_COND_INITIALIZER};

static void dec_run(void) {
    int n = 0;
    for (;;) {
        int c = __atomic_fetch_add(&g_dec.next, 1, __ATOMIC_ACQ_REL);
        if (c >= g_dec.chunks) break;
        int y0 = c * CVK_DEC_ROWS * g_dec.bh;
        int rows = g_dec.h - y0 < CVK_DEC_ROWS * g_dec.bh ? g_dec.h - y0 : CVK_DEC_ROWS * g_dec.bh;
        tex_decode_rgba8(g_dec.fmt, g_dec.src + (size_t)c * CVK_DEC_ROWS * g_dec.row_in, g_dec.w, rows,
                         g_dec.dst + (size_t)y0 * (size_t)g_dec.w * 4);
        n++;
    }
    if (n && __atomic_add_fetch(&g_dec.finished, n, __ATOMIC_ACQ_REL) == g_dec.chunks) {
        pthread_mutex_lock(&g_dec.lock);
        pthread_cond_signal(&g_dec.done);
        pthread_mutex_unlock(&g_dec.lock);
    }
}

static void *dec_worker(void *arg) {
    (void)arg;
    uint64_t seen = 0;
    pthread_mutex_lock(&g_dec.lock);
    for (;;) {
        while (g_dec.gen == seen) pthread_cond_wait(&g_dec.work, &g_dec.lock);
        seen = g_dec.gen;
        pthread_mutex_unlock(&g_dec.lock);
        dec_run();
        pthread_mutex_lock(&g_dec.lock);
    }
    return NULL;
}

/* half the CPU threads (the game's own keep running), at most CVK_DEC_MAX_THREADS */
static int dec_start(void) {
    if (g_dec.threads) return g_dec.threads > 0;
    long n = os_cpu_count() / 2;
    if (n > CVK_DEC_MAX_THREADS) n = CVK_DEC_MAX_THREADS;
    for (long i = 0; i < n; i++) {
        pthread_t t;
        if (pthread_create(&t, NULL, dec_worker, NULL) != 0) break;
        pthread_detach(t);
        g_dec.threads++;
    }
    LOG_I("CVK", "ASTC decode threads: %d", g_dec.threads);
    if (!g_dec.threads) g_dec.threads = -1;
    return g_dec.threads > 0;
}

static void decode_level(int fmt, const uint8_t *src, int w, int h, uint8_t *dst) {
    const TexFormat *f = tex_format(fmt);
    int hb = (h + f->bh - 1) / f->bh, chunks = (hb + CVK_DEC_ROWS - 1) / CVK_DEC_ROWS;
    if ((long)w * h < CVK_DEC_MIN_PIXELS || chunks < 2 || !dec_start()) {
        tex_decode_rgba8(fmt, src, w, h, dst);
        return;
    }
    pthread_mutex_lock(&g_dec.lock);
    g_dec.fmt = fmt;
    g_dec.w = w;
    g_dec.h = h;
    g_dec.bh = f->bh;
    g_dec.chunks = chunks;
    g_dec.row_in = (size_t)((w + f->bw - 1) / f->bw) * f->bpb;
    g_dec.src = src;
    g_dec.dst = dst;
    __atomic_store_n(&g_dec.finished, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_dec.next, 0, __ATOMIC_RELEASE);
    g_dec.gen++;
    pthread_cond_broadcast(&g_dec.work);
    pthread_mutex_unlock(&g_dec.lock);
    dec_run();
    pthread_mutex_lock(&g_dec.lock);
    while (__atomic_load_n(&g_dec.finished, __ATOMIC_ACQUIRE) < chunks) pthread_cond_wait(&g_dec.done, &g_dec.lock);
    pthread_mutex_unlock(&g_dec.lock);
}

/* 0 the guest bytes are the image's, 1 ASTC (decoded to RGBA8), -1 not uploaded */
int cvk_up_kind(const CvkTex *t) {
    const TexFormat *f = tex_format(t->format);
    if (!f || t->samples > 1 || cvk_aspect(cvk_vkformat(t->format)) != VK_IMAGE_ASPECT_COLOR_BIT) return -1;
    if (f->codec == TEX_CODEC_ASTC) return 1;
    if (!f->compressed && f->bpb % 3 == 0) return -1;       /* RGB8 / RGB16 / RGB32: 3 components, Vulkan has 4 */
    return 0;
}

static int upload_level(VkCommandBuffer cmd, CvkTex *t, int kind, int layer, int lvl) {
    const TexLayout *L = &t->L;
    size_t at = (size_t)layer * L->layer_stride + L->lvl_offset[lvl];
    if (at + L->lvl_size[lvl] > t->size) {
        g_out_of_bounds++;
        return 1;                                        /* never in bounds: skipped for good (counted), not retried */
    }
    const uint8_t *src = (const uint8_t *)(uintptr_t)t->addr + at;
    int w = L->lvl_w[lvl], h = L->lvl_h[lvl], d = L->lvl_d[lvl];
    size_t lin = L->lvl_linear_size[lvl];
    size_t out = kind == 1 ? (size_t)w * (size_t)h * (size_t)d * 4 : lin;
    VkBuffer buf;
    VkDeviceSize off;
    uint8_t *dst = stage_alloc(out, &buf, &off);
    if (!dst) {
        g_no_stage++;
        return 0;
    }
    double t0 = cvk_now_ms();
    if (kind == 0) {
        tex_deswizzle_level(L, lvl, src, dst);
        g_ms_deswizzle += cvk_now_ms() - t0;
    } else {
        VkBuffer ib = VK_NULL_HANDLE;                    /* the GPU decoder (cvk_astc.c) reads the blocks from staging */
        VkDeviceSize io = 0;
        uint8_t *blocks = cvk_astc_ready() ? stage_alloc(lin, &ib, &io) : NULL;
        if (!blocks) {
            ib = VK_NULL_HANDLE;
            blocks = scratch(lin);
        }
        if (!blocks) return 0;
        tex_deswizzle_level(L, lvl, src, blocks);
        double t1 = cvk_now_ms();
        g_ms_deswizzle += t1 - t0;
        size_t in_slice = lin / (size_t)d, out_slice = (size_t)w * (size_t)h * 4;
        int on_gpu = 0;
        for (int z = 0; z < d; z++) {
            if (ib && cvk_astc_decode(cmd, t->format, ib, io + z * in_slice, buf, off + z * out_slice, w, h)) {
                on_gpu = 1;
                continue;
            }
            decode_level(t->format, blocks + z * in_slice, w, h, dst + z * out_slice);
        }
        if (on_gpu) cvk_astc_barrier(cmd);
        g_ms_decode += cvk_now_ms() - t1;
    }
    VkBufferImageCopy r = {
        .bufferOffset = off,
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)lvl, L->is3d ? 0u : (uint32_t)layer, 1},
        .imageExtent = {(uint32_t)w, (uint32_t)h, L->is3d ? (uint32_t)d : 1u},
    };
    vkCmdCopyBufferToImage(cmd, buf, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    g_levels++;
    g_bytes += (long)out;
    return 1;
}

int cvk_tex_sync(VkCommandBuffer cmd, CvkTex *t) {
    if (!t || !t->addr || !cvk_tex_image(t)) return 0;
    uint32_t sgen = cvk_buf_submit_gen();
    if (t->filled && t->watch_gen == sgen) return 1;
    int written = cvk_watch_written(t->addr, t->size, t->seen);      /* always asked: it takes the pending writes */
    if (t->filled && !written) {
        t->watch_gen = sgen;
        return 1;
    }
    uint32_t epoch = cvk_watch_epoch();
    if (t->scale != 1.0f) {                              /* a scaled target: the game only draws into it (cvk_scale.c) */
        if (t->filled) g_scaled_writes++;
        t->filled = 1;
        t->seen = epoch;
        t->watch_gen = sgen;
        return 1;
    }
    int kind = cvk_up_kind(t);
    int again = t->filled;
    long bytes_before = g_bytes;
    g_reuploads += again;
    prompts_cz_upload(t->addr, &t->L);                   /* PlayStation / Xbox / keyboard button pictures */
    cvk_texdiag_reupload(t, again);                      /* CVK_DUMP_TEXELS: first upload, or the CPU wrote it again */
    t->filled = 1;
    t->seen = epoch;
    t->watch_gen = sgen;
    if (kind < 0) {
        if (t->format >= 0 && t->format < TEX_FMT_COUNT) g_skipped[t->format]++;
        return 0;
    }
    double t0 = cvk_now_ms();
    cvk_tex_layout(cmd, t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    int layers = t->L.is3d ? 1 : t->L.layers, missed = 0;
    for (int layer = 0; layer < layers; layer++) {
        for (int lvl = 0; lvl < t->L.levels && lvl < t->levels; lvl++) missed |= !upload_level(cmd, t, kind, layer, lvl);
    }
    if (missed) {
        t->filled = 0;                                   /* a level got no staging space: the next use uploads again */
        t->watch_gen = 0;
    }
    g_uploads++;
    if (again) g_reup_bytes += g_bytes - bytes_before;
    cvk_stall_add(CVK_STALL_TEX, cvk_now_ms() - t0);
    return !missed;
}

void cvk_tex_drawn(CvkTex *t) {
    if (!t) return;
    uint32_t sgen = cvk_buf_submit_gen();
    if (t->addr && t->watch_gen != sgen) cvk_watch_written(t->addr, t->size, t->seen);   /* writes before draw are superseded */
    t->filled = 1;
    t->seen = cvk_watch_epoch();
    t->watch_gen = sgen;
}

void cvk_up_report(FILE *out) {
    fprintf(out, "cvk: uploads %ld (%ld levels, %ld MiB), %ld levels out of bounds, %ld without staging space, "
                 "%ld CPU writes to scaled targets not taken", g_uploads, g_levels, g_bytes >> 20, g_out_of_bounds, g_no_stage,
            g_scaled_writes);
    for (int i = 0; i < TEX_FMT_COUNT; i++) {
        if (g_skipped[i]) fprintf(out, ", not uploaded fmt 0x%x: %ld", i, g_skipped[i]);
    }
    fprintf(out, "\n");
    fprintf(out, "cvk: uploads again after a CPU write: %ld (%ld MiB); %.0f ms deswizzling, %.0f ms decoding ASTC "
                 "(on the CPU, or recording the GPU's dispatches)\n", g_reuploads, g_reup_bytes >> 20, g_ms_deswizzle, g_ms_decode);
    cvk_astc_report(out);
}
