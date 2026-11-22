/*
 * CerezaPC NVN OpenGL Backend — Streaming Buffers Arena
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---------------------------------------------------------------- streaming buffer: guest memory -> GL */
#define ARENA_SIZE ((size_t)96 << 20)
static GLuint g_arena;
static size_t g_arena_pos;
static struct { uint64_t addr, size; size_t off; uint32_t gen; } g_acache[8192];
static uint32_t g_arena_gen = 1;

static size_t arena_put_raw(const void *p, size_t n) {
    g_arena_pos = (g_arena_pos + 255) & ~(size_t)255;
    if (g_arena_pos + n > ARENA_SIZE) { HS_IN("buffer streaming: new 96 MB store (glBufferData)", 0); glBufferData(GL_ARRAY_BUFFER_, (ptrdiff_t)ARENA_SIZE, NULL, GL_STREAM_DRAW_); HS_OUT(); g_arena_pos = 0; g_arena_gen++; }
    size_t off = g_arena_pos;
    LONG64 pf0 = pf_now();
    HS_IN("buffer streaming (glBufferSubData)", 0);
    glBufferSubData(GL_ARRAY_BUFFER_, (ptrdiff_t)off, (ptrdiff_t)n, p);
    HS_OUT();
    pf_add(PF_ARENA, pf0); g_pf_arena_bytes += (LONG64)n;
    g_arena_pos += n;
    g_st.arena_bytes += (LONG64)n;
    return off;
}
/* Offset in the streaming buffer of a copy of guest memory [addr, addr+size), made at most once per batch. */
static size_t arena_put(uint64_t addr, uint64_t size) {
    static int nlog;
    if (size > ARENA_SIZE / 4) { logf_limited(&nlog, 10, "nvn_gl: buffer range of %llu bytes clamped to %llu\n", (unsigned long long)size, (unsigned long long)(ARENA_SIZE / 4)); size = ARENA_SIZE / 4; }
    unsigned h = (unsigned)(((addr >> 4) ^ (size * 0x9E3779B1u)) * 2654435761u) >> 19;
    for (int probe = 0; probe < 8; probe++) {
        unsigned i = (h + (unsigned)probe) & 8191;
        if (g_acache[i].gen == g_arena_gen && g_acache[i].addr == addr && g_acache[i].size == size) return g_acache[i].off;
        if (g_acache[i].gen != g_arena_gen) { h = i; break; }
    }
    size_t off = arena_put_raw(P(addr), (size_t)size);      /* may start a new generation */
    h &= 8191;
    g_acache[h].addr = addr; g_acache[h].size = size; g_acache[h].off = off; g_acache[h].gen = g_arena_gen;
    return off;
}

