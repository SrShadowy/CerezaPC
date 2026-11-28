#ifndef PCMENU_INTERNAL_H
#define PCMENU_INTERNAL_H

#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx_options.h"
#include "rebind.h"

enum { A_LIVE, A_CUT, A_FPS, A_MODEL, A_VSYNC, A_WINDOW, A_SIZE, A_SCALE, A_RESTART, A_HUD, A_PROMPTS, A_MENU_SWAP, A_LAYOUT, A_PAGE, A_CHAR, A_PRESET, A_BIND };
enum { PG_NONE, PG_DISPLAY, PG_GRAPHICS, PG_INPUT, PG_COUNT };
enum { PCM_FONT_HEAD, PCM_FONT_UI, PCM_FONT_UIB };

#define ROW_VALUES 16
#define PCM_NROW   45
#define PCM_OPEN_MS  320
#define PCM_CLOSE_MS 220
#define TAN22  0.4040f
#define NOCLIP (-1e9f)

typedef struct {
    const char *key, *label, *help, *env, *dflt;
    int apply, optional;
    const char *val[ROW_VALUES], *name[ROW_VALUES];
    int slot;
} Row;

typedef struct { uint8_t b, g, r; } Rgb;
typedef struct { uint8_t *px; int n, x0, y0, x1, y1; } Layer;

typedef struct {
    int art;
    float x, y, w, h, deg, alpha, ann0, ann1;
    float clip_top; int clip_right;
    float clip2_top; int clip2_right;
    float y0, y1;
} PcmSprite;

typedef struct {
    SRWLOCK lock;
    volatile LONG open, work, job, release;
    ULONGLONG open_at, close_at, cap_t, hint_until;
    int sel, cur[PCM_NROW], start[PCM_NROW], shown[PCM_NROW], lock_why[PCM_NROW];
    int inited, nowin, env_set[PCM_NROW], swap, tab, zone, scroll, ret_sel;
    int page, direct, ch, cap, cap_armed, fam, letter, log, gpu, back_tried;
    int rect[4], tab_y[PG_COUNT], tab_x0[PG_COUNT], tab_x1[PG_COUNT], tab_h;
    int row_y[PCM_NROW], row_h, row_x0[PCM_NROW], row_x1[PCM_NROW], val_x0[PCM_NROW], val_x1[PCM_NROW], close_r[4];
    char raw[PCM_NROW][32];
    uint8_t binds[2][16];
    int binds_on[2];
    uint8_t *back;
    int back_w, back_h;
    unsigned ver, drawn_ver, gen;
    struct { int on, pct, eta, reading; long long done, total; char info[96]; } prep;
} PcmState;

extern PcmState g_pcm;
extern const Rgb C_WHITE, C_RED, P_PAPER, P_PAPER_LO, P_INK, P_INK2, P_MUTE, P_SLATE, P_BRUSH, P_TEAL, P_TEAL_D, P_TRACK;
const Row *pcm_row(int i);
const char *pcm_tab_name(int t);
const char *pcm_tab_help(int t);
int pcm_row_tab(int i);
int pcm_row_on(int i);
int pcm_row_count(int i);
int pcm_draw_ready(void);
void pcm_add_work(LONG bit);
int pcm_fonts_init(void);
int pcm_fonts_ready(void);
void pcm_alloc_panel(int pw, int ph);
uint8_t *pcm_panel_buf(int *pw, int *ph);
void pcm_set_layer(Layer *l);
void pcm_layer_clear(Layer *l);
void pcm_layer_over(const Layer *l);
float pcm_smooth_noise(float x, unsigned seed);
float pcm_clamp01(float v);
Rgb pcm_mix(Rgb a, Rgb b, float t);
void pcm_put(int x, int y, Rgb c, float a);
void pcm_rect(int x, int y, int w, int h, Rgb c, float a);
void pcm_hgrad_a(int x, int y, int w, int h, Rgb a, Rgb b, float a0, float a1);
void pcm_disc(float cx, float cy, float r, Rgb c, float ring);
void pcm_soft_disc(float cx, float cy, float r, Rgb c, float a);
void pcm_paper_ground(int W, int H, float s);
void pcm_paper_grain(int W, int H);
void pcm_brush_bar(float x, float y, float w, float h, float frac, Rgb c, float a, unsigned seed);
float pcm_text_w(int font_id, const char *s, float px, float track);
float pcm_text_a(int font_id, float x, int base, const char *s, float px, Rgb col, float track, float alpha);
float pcm_text(int font_id, float x, int base, const char *s, float px, Rgb col, float track);
int pcm_wrap(int font_id, char lines[][160], int maxl, const char *s, float px, float track, float width);

float pcm_scale_of(int W, int H);
float pcm_panel_edge(float s);
void pcm_drop_pbg(void);
void pcm_drop_bg(void);
const Layer *pcm_words_layer(void);
void pcm_draw_panel(int W, int H);
void pcm_draw_hint(int W, int H);
void pcm_draw_prep(int W, int H);

void pcm_binds_show(void);
void pcm_binds_load(void);
void pcm_tab_first(void);
void pcm_tab_step(int d);
void pcm_page_go(int page);
void pcm_menu_init(void);
const char *pcm_pad_name(int b);
const char *pcm_row_label(int i);
const char *pcm_val_name(int i);
int pcm_row_restart(int i);
void pcm_set_value(int i, int k);
void pcm_change(int i, int dir, int wrap);
int pcm_activate(int i, int dir);

int nvn_front_post_pcmenu(void);
#endif
