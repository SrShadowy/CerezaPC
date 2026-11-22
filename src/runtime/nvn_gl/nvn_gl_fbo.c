/*
 * CerezaPC NVN OpenGL Backend — Framebuffer Object Management
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---------------------------------------------------------------- framebuffers */
typedef struct { GLuint color[8], depth; int n, dkind; } FboKey;
static struct { FboKey k; GLuint fbo; int w, h, used; } g_fbos[256];
static int g_fbo_next;
static void fbo_purge(GLuint tex) {
    for (int i = 0; i < 256; i++) {
        if (!g_fbos[i].used) continue;
        int hit = g_fbos[i].k.depth == tex;
        for (int j = 0; j < 8; j++) hit |= g_fbos[i].k.color[j] == tex;
        if (hit) { glDeleteFramebuffers(1, &g_fbos[i].fbo); g_fbos[i].used = 0; }
    }
}
static GLuint fbo_get(const FboKey *k) {
    static int nlog;
    for (int i = 0; i < 256; i++) if (g_fbos[i].used && !memcmp(&g_fbos[i].k, k, sizeof *k)) return g_fbos[i].fbo;
    int slot = -1;
    for (int i = 0; i < 256 && slot < 0; i++) if (!g_fbos[i].used) slot = i;
    if (slot < 0) { slot = g_fbo_next++ & 255; glDeleteFramebuffers(1, &g_fbos[slot].fbo); }
    GLuint fbo = 0;
    GLenum bufs[8];
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER_, fbo);
    for (int i = 0; i < 8; i++) {
        bufs[i] = i < k->n && k->color[i] ? GL_COLOR_ATTACHMENT0_ + (GLenum)i : GL_NONE;
        if (i < k->n && k->color[i]) glFramebufferTexture(GL_FRAMEBUFFER_, GL_COLOR_ATTACHMENT0_ + (GLenum)i, k->color[i], 0);
    }
    if (k->depth) glFramebufferTexture(GL_FRAMEBUFFER_, k->dkind == 3 ? GL_DEPTH_STENCIL_ATTACHMENT_ : k->dkind == 2 ? GL_STENCIL_ATTACHMENT_ : GL_DEPTH_ATTACHMENT_, k->depth, 0);
    glDrawBuffers(8, bufs);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER_);
    g_st.fbo_made++;
    if (st != GL_FRAMEBUFFER_COMPLETE_) {
        g_st.fbo_bad++;
        logf_limited(&nlog, 20, "nvn_gl: framebuffer incomplete (status 0x%x): %d colour targets (first gl %u), depth gl %u kind %d\n", st, k->n, k->color[0], k->depth, k->dkind);
    }
    g_fbos[slot].k = *k; g_fbos[slot].fbo = fbo; g_fbos[slot].used = 1;
    return fbo;
}

