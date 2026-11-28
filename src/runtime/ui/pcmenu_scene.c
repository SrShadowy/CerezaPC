#include "pcmenu_internal.h"

static PcmSprite *g_emit;
static int g_emit_n, g_emit_max;

int pcmenu_wants_backdrop(void) { return g_pcm.open && !g_pcm.back_tried; }

void pcmenu_set_backdrop(const uint8_t *bgra, int w, int h) {
    AcquireSRWLockExclusive(&g_pcm.lock);
    free(g_pcm.back);
    g_pcm.back = NULL;
    g_pcm.back_tried = 1;
    if (bgra && w > 0 && h > 0 && (g_pcm.back = malloc((size_t)w * h * 4))) {
        memcpy(g_pcm.back, bgra, (size_t)w * h * 4);
        g_pcm.back_w = w;
        g_pcm.back_h = h;
    }
    pcm_drop_pbg();
    g_pcm.ver++;
    ReleaseSRWLockExclusive(&g_pcm.lock);
}

void pcmenu_prep_show(int pct, long long done, long long total, int eta, int reading, const char *info) {
    AcquireSRWLockExclusive(&g_pcm.lock);
    pcm_draw_ready();
    if (!g_pcm.prep.on || g_pcm.prep.pct != pct || g_pcm.prep.done != done ||
        g_pcm.prep.total != total || g_pcm.prep.eta != eta || g_pcm.prep.reading != reading) {
        g_pcm.ver++;
    }
    g_pcm.prep.on = 1;
    g_pcm.prep.pct = pct;
    g_pcm.prep.done = done;
    g_pcm.prep.total = total;
    g_pcm.prep.eta = eta;
    g_pcm.prep.reading = reading;
    snprintf(g_pcm.prep.info, sizeof g_pcm.prep.info, "%s", info ? info : "");
    ReleaseSRWLockExclusive(&g_pcm.lock);
}

void pcmenu_prep_hide(void) {
    AcquireSRWLockExclusive(&g_pcm.lock);
    g_pcm.prep.on = 0;
    g_pcm.ver++;
    pcm_drop_bg();
    ReleaseSRWLockExclusive(&g_pcm.lock);
}

static int hint_on(void) {
    ULONGLONG u = g_pcm.hint_until;
    if (!u) return 0;
    if (GetTickCount64() < u) return 1;
    g_pcm.hint_until = 0;
    return 0;
}

static DWORD WINAPI hint_late_job(LPVOID arg) {
    (void)arg;
    Sleep(500);
    nvn_front_post_pcmenu();
    return 0;
}

void pcmenu_hint(void) {                                   /* nnfs.c, a guest thread: the pause menu is opening */
    static int ms = -1, shown;
    static char when[16] = "first";                        /* graphics.ini pause_hint: first (the first pause of each start), always, off */
    if (ms < 0) {
        const char *e = getenv("WT_PCMENU_HINT");        /* seconds; 0 = never */
        ms = e ? atoi(e) * 1000 : 8000;
        gfx_ini_get("pause_hint", when, sizeof when);
        if (!_stricmp(when, "off")) ms = 0;
    }
    if (g_pcm.open || !ms || (shown && _stricmp(when, "always"))) return;
    shown = 1;
    AcquireSRWLockExclusive(&g_pcm.lock);
    int ok = pcm_draw_ready();
    ReleaseSRWLockExclusive(&g_pcm.lock);
    if (!ok) return;
    g_pcm.hint_until = GetTickCount64() + (ULONGLONG)ms;
    printf("pcmenu: the game's pause menu opened: the hint is shown for %d s\n", ms / 1000);
    nvn_front_post_pcmenu();                               /* its pixels into the staging buffer; the game's presents copy them */
    if (getenv("WT_PCMENU_SHOT")) {
        HANDLE th = CreateThread(NULL, 0, hint_late_job, NULL, 0, NULL);
        if (th) CloseHandle(th);
    }
}

int pcmenu_is_open(void) { return g_pcm.open != 0; }
int pcmenu_kind(void)    { return g_pcm.open ? 1 : g_pcm.prep.on ? 3 : hint_on() ? 2 : 0; }
int pcmenu_settled(void) { return pcmenu_kind() != 1 || (!g_pcm.close_at && GetTickCount64() - g_pcm.open_at >= 1000); }
int pcmenu_visible(void) { return pcmenu_kind() != 0; }

int pcmenu_panel_size(int W, int H, int r[4], unsigned *gen) {
    static int drawn_kind = -1, for_w, for_h;
    int kind = pcmenu_kind();
    if (!kind) return 0;
    AcquireSRWLockExclusive(&g_pcm.lock);
    if (g_pcm.drawn_ver != g_pcm.ver || for_w != W || for_h != H || drawn_kind != kind) {
        if (kind == 1) pcm_draw_panel(W, H);
        else if (kind == 3) pcm_draw_prep(W, H);
        else pcm_draw_hint(W, H);
        g_pcm.drawn_ver = g_pcm.ver;
        for_w = W;
        for_h = H;
        drawn_kind = kind;
        g_pcm.gen++;
    }
    memcpy(r, g_pcm.rect, sizeof g_pcm.rect);
    *gen = g_pcm.gen;
    ReleaseSRWLockExclusive(&g_pcm.lock);
    return pcm_panel_buf(NULL, NULL) != NULL;
}

void pcmenu_panel_read(void *dst, int w, int h) {
    AcquireSRWLockExclusive(&g_pcm.lock);
    int pw, ph;
    uint8_t *px = pcm_panel_buf(&pw, &ph);
    if (px && w == pw && h == ph) memcpy(dst, px, (size_t)w * h * 4);
    ReleaseSRWLockExclusive(&g_pcm.lock);
}

int pcmenu_take_work(void) {
    InterlockedExchange(&g_pcm.job, 0);
    return (int)InterlockedExchange(&g_pcm.work, 0);
}

void pcmenu_gpu(int on) {
    AcquireSRWLockExclusive(&g_pcm.lock);
    if (g_pcm.gpu != (on != 0)) {
        g_pcm.gpu = on != 0;
        g_pcm.drawn_ver = ~0u;
        pcm_drop_pbg();
    }
    ReleaseSRWLockExclusive(&g_pcm.lock);
}

static float ease_out(float t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    float u = 1 - t;
    return 1 - u * u * u;
}

static void emit(int art, float x, float y, float w, float h, float alpha, float clip_top, int clip_right, float clip2_top, int clip2_right, float y0, float y1) {
    if (g_emit_n >= g_emit_max || alpha <= 0) return;
    PcmSprite e = {art, x, y, w, h, 0, alpha, 0, 0, clip_top, clip_right, clip2_top, clip2_right, y0, y1};
    g_emit[g_emit_n++] = e;
}

int pcmenu_gpu_scene(int W, int H, PcmSprite *out, int max, int *over_game) {
    int kind = pcmenu_kind(), can = *over_game;
    *over_game = 0;
    if (kind != 1 && kind != 3) return 0;
    AcquireSRWLockExclusive(&g_pcm.lock);
    float s = pcm_scale_of(W, H);
    ULONGLONG now = GetTickCount64();
    g_emit = out; g_emit_n = 0; g_emit_max = max;
    PcmSprite words = {-2, 0, 0, (float)W, (float)H, 0, 1, 0, 0, NOCLIP, 0, NOCLIP, 0, 0, 0};
    if (kind == 1) {
        float edge = pcm_panel_edge(s);
        if (!can) {
            if (g_emit_n < max) out[g_emit_n++] = words;
        } else {
            *over_game = 1;
            float open = g_pcm.close_at ? 1 - ease_out((float)(now - g_pcm.close_at) / PCM_CLOSE_MS)
                                        : ease_out((float)(now - g_pcm.open_at) / PCM_OPEN_MS);
            float dx = (1 - open) * (W - edge), ex = edge + dx, fw = (float)W, fh = (float)H;
            emit(-3, dx, 0, fw, fh, 1, ex, 1, NOCLIP, 0, 0, 0);
            if (open >= 1 && !g_pcm.close_at) {
                emit(-2, 0, 0, fw, fh, 1, edge, 1, NOCLIP, 0, 0, 0);
            } else {
                float rows_top = fh, rows_bot = 0;
                int k = 0, nshow = 0;
                for (int i = 0; i < PCM_NROW; i++) nshow += g_pcm.row_y[i] >= 0;
                float stag = nshow > 1 ? (0.2f / (nshow - 1) < 0.04f ? 0.2f / (nshow - 1) : 0.04f) : 0;
                for (int i = 0; i < PCM_NROW; i++) {
                    if (g_pcm.row_y[i] < 0) continue;
                    float y0 = (float)g_pcm.row_y[i], y1 = y0 + g_pcm.row_h;
                    if (y0 < rows_top) rows_top = y0;
                    if (y1 > rows_bot) rows_bot = y1;
                    float p = g_pcm.close_at ? open : ease_out(((float)(now - g_pcm.open_at) / 1000 - 0.06f - k * stag) / 0.24f);
                    float sh = (1 - p) * 70 * s;
                    emit(-2, dx + sh, 0, fw, fh, p, ex, 1, NOCLIP, 0, y0, y1);
                    k++;
                }
                if (rows_top > rows_bot) {
                    emit(-2, dx, 0, fw, fh, 1, ex, 1, NOCLIP, 0, 0, 0);
                } else {
                    emit(-2, dx, 0, fw, fh, 1, ex, 1, NOCLIP, 0, 0, rows_top);
                    emit(-2, dx, 0, fw, fh, 1, ex, 1, NOCLIP, 0, rows_bot, fh);
                }
            }
        }
    }
    int n = g_emit_n;
    g_emit = NULL; g_emit_n = g_emit_max = 0;
    ReleaseSRWLockExclusive(&g_pcm.lock);
    return n;
}

int pcmenu_layer_read(int which, void *dst, int w, int h) {          /* the layer's pixels (w x h, the panel's size): 0 when there are none */
    const Layer *l = which == 2 ? pcm_words_layer() : NULL;
    int ok = 0;
    AcquireSRWLockExclusive(&g_pcm.lock);
    int pw, ph;
    pcm_panel_buf(&pw, &ph);
    if (l && l->px && w == pw && h == ph && l->n == w * h && l->x1 > l->x0) {
        memcpy(dst, l->px, (size_t)w * h * 4);
        ok = 1;
    }
    ReleaseSRWLockExclusive(&g_pcm.lock);
    return ok;
}
