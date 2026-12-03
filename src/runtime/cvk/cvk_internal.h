/*
 * CerezaPC cvk — internal contract shared by the cvk modules only (not by other engines).
 * Linux First: POSIX / C11. Budget: <= 120 lines.
 */
#ifndef CEREZA_CVK_INTERNAL_H
#define CEREZA_CVK_INTERNAL_H

#include <pthread.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>

#include "cvk.h"
#include "cereza_log.h"
#include "nvn_vk_state.h"           /* guest layouts shared with the game: NvnVkTexBuilder, NvnVkTexView; nvn_hnew/hobj */

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define RET(v) (c->x[0] = (uint64_t)(v))

/* object tags written at guest object + 8 (cvk's own, never mixed with another engine's objects) */
enum { CVK_K_DEV = 0x6476636bu, CVK_K_TEX = 0x7476636bu, CVK_K_WIN = 0x7776636bu, CVK_K_QUEUE = 0x7176636bu,
       CVK_K_SYNC = 0x7376636bu, CVK_K_CMD = 0x6376636bu, CVK_K_PROG = 0x7076636bu, CVK_K_TPOOL = 0x5476636bu,
       CVK_K_SPOOL = 0x5376636bu, CVK_K_EVENT = 0x4576636bu };

#define CVK_EXEC_SLOTS 2

typedef struct {
    void *window;                            /* SDL_Window * (Linux, macOS) or HWND (Windows): cvk_wsi_*.c */
    VkInstance inst;
    VkPhysicalDevice gpu;
    VkDevice dev;
    VkQueue queue;
    uint32_t qfamily;
    VkPhysicalDeviceProperties props;
    VkPhysicalDeviceMemoryProperties memp;
    VkCommandPool pool;
    VkCommandBuffer xcmd[CVK_EXEC_SLOTS];
    VkFence xfence[CVK_EXEC_SLOTS];
    pthread_mutex_t lock;           /* one submit / present at a time */
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;
    VkFormat sc_format;
    VkExtent2D sc_extent;
    uint32_t sc_count;
    VkImage sc_images[8];
    VkImageView sc_views[8];        /* the post-processing passes draw into them (cvk_post.c) */
    VkSemaphore sem_acquired, sem_done;
    VkFence present_fence;
    VkCommandBuffer present_cmd;
    uint8_t has_border, has_minmax, has_mirror_clamp;   /* optional sampler features the device enabled */
    uint8_t has_clip_control, has_depth_bounds, has_wide_lines, has_depth_clamp, has_logic_op, has_gpl, has_dyn_clamp;   /* gpl: cvk_gpl.c */
} CvkDevice;
extern CvkDevice g_cvk;

#include "cvk_res.h"             /* textures, views, samplers, uploads, write watch */

typedef struct { int count, interval, active, crop[4]; CvkTex *tex[8]; } CvkWindow;
typedef struct {
    uint64_t code, cdata;           /* guest addresses: program header + code (compute: code), constant section (c1) */
    uint32_t code_size, cdata_size, local[3], smem, lmem, tess[4];
    int valid;
} CvkStage;
typedef struct {
    CvkStage st[6];
    struct CvkShader *sh[6];        /* the translated stages (cvk_shq.c), valid once ready == gen */
    uint32_t gen, ready;            /* SetShaders count; the count whose stages are in sh */
} CvkProgram;     /* NVN stages: 0 vertex 1 fragment 2 geometry 3 tess ctl 4 tess eval 5 compute */
typedef struct { uint64_t mem, pool, offset; uint32_t count; CvkTex **tex; NvnVkTexView *view; } CvkTexPool;
typedef struct { uint64_t mem, pool, offset; uint32_t count; uint8_t (*params)[48]; VkSampler *vk; } CvkSmpPool;

/* a recorded NVN command buffer: a byte stream of CvkOp headers, each followed by `blob` bytes */
typedef struct { uint32_t op, blob; uint64_t a[6]; } CvkOp;
typedef struct {
    uint8_t *data;
    size_t len, cap;
    int recording;
    int64_t copy_row_stride, copy_image_stride;   /* SetCopyRowStride / SetCopyImageStride: taken by the copies recorded */
    uint64_t mem_callback, mem_callback_data;
} CvkCmdBuf;
enum { CVK_OP_CALL = 1, CVK_OP_SET_RTS, CVK_OP_CLEAR_COLOR, CVK_OP_CLEAR_DS, CVK_OP_PENDING, CVK_OP_SET, CVK_OP_DEFER,
       CVK_OP_DRAW, CVK_OP_UBO_UPDATE, CVK_OP_BARRIER, CVK_OP_DISPATCH, CVK_OP_XFER };

int cvk_device_init(void *window);
uint32_t cvk_memory_type(uint32_t bits, VkMemoryPropertyFlags want);
int cvk_swap_init(void);
void cvk_swap_present(CvkTex *t);
void cvk_swap_flush(void);
int cvk_diag_read_window(CvkTex *t, uint8_t **bgra, int *w, int *h);   /* cvk_diag.c: the window texture as BGRA pixels, malloc'd (the caller frees); 1 = read */
/* cvk_stats.c: the info overlay (graphics.ini info_overlay): the present counts the game's frames and the pictures shown; the box's pixels
 * (BGRA) and where they go, 0 when the overlay is off. */
typedef struct { const uint8_t *bgra; int w, h, x, y; unsigned gen; } CvkOverlay;
void cvk_stats_game_frame(void);
void cvk_stats_shown_frame(void);
int cvk_stats_overlay(VkExtent2D tex, VkExtent2D win, CvkOverlay *out);
/* cvk_swap.c: frame generation's state for the overlay: off; on (generating); on but the game takes every refresh (60 fps
 * on the 60 Hz clock); on but the swapchain is not FIFO (vsync other than on / display); on but paused (menu, first start) */
enum { CVK_FGS_OFF, CVK_FGS_ON, CVK_FGS_NO_ROOM, CVK_FGS_NEEDS_FIFO, CVK_FGS_PAUSED };
int cvk_swap_fg_state(void);
int cvk_swap_present_menu(void);                       /* the PC menu alone, the game being held */
VkFormat cvk_vkformat(int nvn_format);
VkImageAspectFlags cvk_aspect(VkFormat f);
VkFormat cvk_vertex_format(int nvn_format, int *kind);     /* kind: 0 float, 1 uint, 2 sint */
ImportFn cvk_pick_obj(const char *name);
int cvk_depth_mode(void);                                  /* nvnDeviceSetDepthMode: 0 near is -w, 1 near is 0 */
uint64_t cvk_device_guest(void);                           /* the game's NVNdevice */
ImportFn cvk_pick_cmd(const char *name);
ImportFn cvk_pick_get(const char *name);                  /* cvk_get.c: queries, events, entries without effect */
CvkCmdBuf *cvk_cmd_of(uint64_t guest);
void cvk_exec_submit(CvkCmdBuf *cb);
void cvk_exec_drain(void);                  /* the pending submit done and copied back (nvnSyncWait, nvnQueueFinish) */
void cvk_exec_drain_locked(void);           /* same, with g_cvk.lock held */
void cvk_exec_wait_slot(int slot);          /* wait and copy back one slot, with g_cvk.lock held (cvk_buf.c) */
void cvk_pending_report(FILE *out);
ImportFn cvk_pick_pending(const char *name);
void cvk_diag_present(CvkTex *t);
void cvk_diag_window(VkImage img, VkExtent2D ext, VkFormat fmt);   /* CEREZA_SHOT_WINDOW: before vkQueuePresentKHR */
void cvk_diag_texture(CvkTex *t, const NvnVkTexView *v);   /* CVK_DUMP_TEX: at its registration in a texture pool */
enum { CVK_STALL_WAIT, CVK_STALL_VARIANT, CVK_STALL_PIPE, CVK_STALL_COMP, CVK_STALL_TEX, CVK_STALL_RECORD, CVK_STALL_GPU, CVK_STALL_AFTER, CVK_STALL_FLUSH, CVK_STALL_PRESENT, CVK_STALL_PACE, CVK_STALL_DRAIN, CVK_STALL_COUNT };   /* cvk_stall.c */
double cvk_now_ms(void);
void cvk_stall_add(int kind, double ms);
void cvk_stall_frame(void);
void cvk_stall_report(FILE *out);

/* display pacing (display.c) and pools (nvn_stub.c) */
void display_present_plan(int vulkan);
void display_present_done(int fight);
void display_pace(void);
void display_set_interval(int n);
void display_clock_sample(uint64_t index_ptr);
int display_wait_refresh(void);
int nvn_pool_range(uint64_t pool, uint64_t *mem, uint64_t *size);

#endif /* CEREZA_CVK_INTERNAL_H */
