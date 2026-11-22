/*
 * CerezaPC NVN OpenGL Backend — Deferred Deletions & Sync Primitives
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---------------------------------------------------------------- deferred deletion (objects finalized on guest threads) */
static CRITICAL_SECTION g_dead_lock;
static struct { int kind; void *p; } *g_dead;
static int g_dead_n, g_dead_cap;
static void defer_free(int kind, void *p) {
    EnterCriticalSection(&g_dead_lock);
    if (g_dead_n == g_dead_cap) { g_dead_cap = g_dead_cap ? g_dead_cap * 2 : 256; g_dead = realloc(g_dead, sizeof *g_dead * (size_t)g_dead_cap); }
    g_dead[g_dead_n].kind = kind; g_dead[g_dead_n++].p = p;
    LeaveCriticalSection(&g_dead_lock);
}
static void gl_housekeeping(void) {
    if (!g_dead_n) return;
    EnterCriticalSection(&g_dead_lock);
    for (int i = 0; i < g_dead_n; i++) {
        if (g_dead[i].kind == K_TEX) tex_free_gl(g_dead[i].p);
        else if (g_dead[i].kind == K_PROG) {
            Prog *p = g_dead[i].p;
            for (int s = 0; s < 6; s++) { if (p->st[s].gl) glDeleteProgramsARB(1, &p->st[s].gl); if (p->st[s].glsl && (s > 1 || g_shc_off > 0)) glDeleteProgram(p->st[s].glsl); free(p->st[s].text); memset(&p->st[s], 0, sizeof p->st[s]); }
        }
    }
    g_dead_n = 0;
    LeaveCriticalSection(&g_dead_lock);
}

