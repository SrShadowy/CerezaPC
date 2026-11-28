/* Internal contract shared between nnpad_cfg.c, nnpad_sdl.c, nnpad_tool.c, and tests/test_pad.c.
 * Budget: <= 120 lines (POD types, constants, and function signatures only). */
#ifndef NNPAD_INTERNAL_H
#define NNPAD_INTERNAL_H

#include <stddef.h>
#include <windows.h>
#include <SDL3/SDL.h>
#include "nnpad.h"

#define MAXDEV 16
#define MAXCFG 64

enum { SK_NONE = 0, SK_BTN, SK_AXP, SK_AXN, SK_HAT, SK_AXF };

typedef struct {
    unsigned char kind, raw;
    short idx;
} Src;

typedef struct {
    char guid[40], name[80];
    int layout;
    float dz, outer, trig, rstr;
    int rumble;
    int inv[4];
    Src axis[4];
    char has_axis[4];
    Src map[16][4];
    int nmap[16];
} DevCfg;

typedef struct {
    char path[MAX_PATH];
    ULONGLONG mtime;
    DevCfg def;
    DevCfg dev[MAXCFG];
    int ndev;
    char pguid[8][40];
    int pnone[8];
    char ignore[16][40];
    int nignore;
    int kb_player;
    int kb_vk[KB_N];
    int mouse_cam, mouse_inv;
    float mouse_sens;
    int prompts;
    int menu_swap;
    unsigned char bind[2][16];
    int bind_on[2];
    int input;
} Cfg;

typedef struct {
    int used, ignored;
    SDL_JoystickID id;
    SDL_Gamepad *gp;
    SDL_Joystick *js;
    int slot, wireless, dropped, nbtn, naxes, nhats, gtype, has_accel, has_gyro, virt;
    char guid[40], name[80];
    Uint16 rl, rh;
    ULONGLONG rsent;
    int armed;
} Dev;

extern Cfg g_nnpad_cfg;
extern Dev g_nnpad_dev[MAXDEV];
extern int g_nnpad_sdl_ok, g_nnpad_inited, g_nnpad_only_virtual, g_nnpad_quiet;

extern const char *const g_nnpad_pro[16];
extern const char *const g_nnpad_stk[4];
extern const char *const g_nnpad_kbn[KB_N];
extern const char *const g_nnpad_prompts_name[5];

#define nnpad_say(...) do { if (!g_nnpad_quiet) printf(__VA_ARGS__); } while (0)

void nnpad_lock(void);
void nnpad_unlock(void);
const char *nnpad_default_ini_text(void);

Src   nnpad_src_mk(int kind, int idx, int raw);
void  nnpad_src_name(Src s, char *o, size_t n);
int   nnpad_src_parse(const char *t, Src *s);
int   nnpad_prompts_value(const char *val);
void  nnpad_cfg_init_dev(DevCfg *d);
char *nnpad_read_file(const char *path, size_t *len);
ULONGLONG nnpad_file_mtime(const char *path);
void  nnpad_make_dirs(const char *file);
void  nnpad_cfg_load(int first);
int   nnpad_cfg_key_set(const char *key, const char *val);
void  nnpad_write_device(const Dev *d, const DevCfg *c);

const DevCfg *nnpad_dev_cfg(const Dev *d);
float nnpad_eff_f(const Dev *d, size_t off);
int   nnpad_eff_layout(const Dev *d);
int   nnpad_def_map(const Dev *d, int labels, int b, Src *o);
float nnpad_src_val(const Dev *d, Src s);
void  nnpad_dev_state(Dev *d, NnPadState *o);
Dev  *nnpad_dev_of(int player);
const Dev *nnpad_best_gamepad_locked(void);
void  nnpad_reassign_all(void);
int   nnpad_active_sources(const Dev *d, char out[][24], int max);
const char *nnpad_menu_swap_setting(void);
int   nnpad_menu_swap_set(const char *val);

#endif /* NNPAD_INTERNAL_H */
