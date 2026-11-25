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
       CVK_K_SPOOL = 0x5376636bu };

typedef struct {
    SDL_Window *window;
    VkInstance inst;
    VkPhysicalDevice gpu;
    VkDevice dev;
    VkQueue queue;
    uint32_t qfamily;
    VkPhysicalDeviceProperties props;
    VkPhysicalDeviceMemoryProperties memp;
    VkCommandPool pool;
    VkCommandBuffer xcmd;           /* command list replay (cvk_exec.c) */
    VkFence xfence;
    pthread_mutex_t lock;           /* one submit / present at a time */
    VkSurfaceKHR surface;           /* swapchain (cvk_swap.c) */
    VkSwapchainKHR swapchain;
    VkFormat sc_format;
    VkExtent2D sc_extent;
    uint32_t sc_count;
    VkImage sc_images[8];
    VkSemaphore sem_acquired, sem_done;
    VkFence present_fence;
    VkCommandBuffer present_cmd;
} CvkDevice;
extern CvkDevice g_cvk;

typedef struct CvkTex {
    NvnVkTexBuilder b;              /* the builder it was made from */
    uint64_t addr;                  /* guest address of the texels */
    uint64_t size;                  /* bytes of storage (all levels, layers) */
    int width, height, depth, levels, format, target, samples, dsmode, flags;
    uint32_t stride;
    uint8_t swz[4];
    uint8_t bh_log2, is_linear;
    VkImage image;                  /* made at first use as a target / for present (cvk_tex_image) */
    VkDeviceMemory memory;
    VkImageView view;               /* attachment view: level 0, layer 0 */
    VkFormat vkformat;
    VkImageAspectFlags aspect;
    VkImageLayout layout;
} CvkTex;

typedef struct { int count, interval, active, crop[4]; CvkTex *tex[8]; } CvkWindow;
typedef struct {
    uint64_t code, cdata;           /* guest addresses: program header + code (compute: code), constant section (c1) */
    uint32_t code_size, cdata_size, local[3], smem, lmem;
    int valid;
} CvkStage;
typedef struct { CvkStage st[6]; } CvkProgram;     /* NVN stages: 0 vertex 1 fragment 2 geometry 3 tess ctl 4 tess eval 5 compute */
typedef struct { uint64_t mem; uint32_t count; CvkTex **tex; NvnVkTexView *view; } CvkTexPool;
typedef struct { uint64_t mem; uint32_t count; uint8_t (*params)[48]; } CvkSmpPool;

/* a recorded NVN command buffer: a byte stream of CvkOp headers, each followed by `blob` bytes */
typedef struct { uint32_t op, blob; uint64_t a[6]; } CvkOp;
typedef struct { uint8_t *data; size_t len, cap; int recording; } CvkCmdBuf;
enum { CVK_OP_CALL = 1, CVK_OP_SET_RTS, CVK_OP_CLEAR_COLOR, CVK_OP_CLEAR_DS, CVK_OP_PENDING };

/* cvk_device.c / cvk_swap.c */
int cvk_device_init(SDL_Window *window);
uint32_t cvk_memory_type(uint32_t bits, VkMemoryPropertyFlags want);
int cvk_swap_init(void);
void cvk_swap_present(CvkTex *t);
/* cvk_fmt.c */
VkFormat cvk_vkformat(int nvn_format);
VkImageAspectFlags cvk_aspect(VkFormat f);
/* cvk_tex.c */
ImportFn cvk_pick_tex(const char *name);
CvkTex *cvk_tex_of(uint64_t guest);
int cvk_tex_image(CvkTex *t);
void cvk_tex_layout(VkCommandBuffer cmd, CvkTex *t, VkImageLayout to);
/* cvk_obj.c / cvk_cmd.c / cvk_exec.c / cvk_diag.c */
ImportFn cvk_pick_obj(const char *name);
ImportFn cvk_pick_cmd(const char *name);
CvkCmdBuf *cvk_cmd_of(uint64_t guest);
void cvk_exec_submit(CvkCmdBuf *cb);
void cvk_pending_report(FILE *out);
void cvk_tex_report(FILE *out);
ImportFn cvk_pick_pending(const char *name);
void cvk_diag_present(CvkTex *t);

/* display pacing (display.c) and pools (nvn_stub.c) */
void display_present_plan(int vulkan);
void display_present_done(int fight);
void display_pace(void);
void display_set_interval(int n);
void display_clock_sample(uint64_t index_ptr);
int display_wait_refresh(void);
int nvn_pool_range(uint64_t pool, uint64_t *mem, uint64_t *size);

#endif /* CEREZA_CVK_INTERNAL_H */
