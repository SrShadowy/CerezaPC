/*
 * CerezaPC cvk — swapchain and presentation of the game's window texture.
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * The present copies the NVN window texture onto the swapchain image with a blit. The scaling filter and the
 * aspect handling come from graphics.ini in milestone M7 (cvk_scale.c); until then the picture fills the window.
 */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cvk_sh.h"
#include "cvk_post.h"
#include "cvk_fg.h"
#include "gfx_options.h"
#include "pcmenu_vk.h"

static void destroy_swapchain(void) {
    if (g_cvk.swapchain) vkQueueWaitIdle(g_cvk.queue);      /* its images may still be read by the queue */
    for (uint32_t i = 0; i < g_cvk.sc_count && i < 8; i++) {
        if (g_cvk.sc_views[i]) vkDestroyImageView(g_cvk.dev, g_cvk.sc_views[i], NULL);
        g_cvk.sc_views[i] = VK_NULL_HANDLE;
    }
    if (g_cvk.swapchain) vkDestroySwapchainKHR(g_cvk.dev, g_cvk.swapchain, NULL);
    g_cvk.swapchain = VK_NULL_HANDLE;
    g_cvk.sc_count = 0;
}

static VkSurfaceFormatKHR pick_surface_format(void) {
    uint32_t n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_cvk.gpu, g_cvk.surface, &n, NULL);
    VkSurfaceFormatKHR *list = calloc(n ? n : 1, sizeof *list);
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_cvk.gpu, g_cvk.surface, &n, list);
    VkSurfaceFormatKHR pick = list[0];
    for (uint32_t i = 0; i < n; i++) {
        int unorm8 = list[i].format == VK_FORMAT_B8G8R8A8_UNORM || list[i].format == VK_FORMAT_R8G8B8A8_UNORM;
        if (unorm8 && list[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            pick = list[i];
            break;
        }
    }
    free(list);
    return pick;
}

/* graphics.ini vsync (gfx_options present; WT_VK_PRESENT wins): 1 on -> FIFO, 2 off -> IMMEDIATE, 3 mailbox -> MAILBOX,
 * 0 clock / 5 auto -> MAILBOX (else IMMEDIATE) with the frame paced by display.c's clock, 4 display -> FIFO.
 * A mode the surface lacks falls back to FIFO, which every surface has. */
static VkPresentModeKHR g_present_mode;       /* the mode of the current swapchain (frame generation needs a FIFO one) */

static VkPresentModeKHR present_mode(void) {
    static const VkPresentModeKHR want[6][2] = {
        {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR}, {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_FIFO_KHR},
        {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_FIFO_KHR}, {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_FIFO_KHR},
        {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_FIFO_KHR}, {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR}};
    VkPresentModeKHR have[8];
    uint32_t n = 8;
    vkGetPhysicalDeviceSurfacePresentModesKHR(g_cvk.gpu, g_cvk.surface, &n, have);
    int opt = gfx_options()->present;
    if (opt < 0 || opt > 5) opt = 5;
    /* Wayland: KWin FIFO blocks vkAcquireNextImageKHR (~38 ms at 144 Hz); MAILBOX is tear-free and paced by display.c. */
    const char *video = SDL_GetCurrentVideoDriver();
    if ((opt == 1 || opt == 4) && video && !strcmp(video, "wayland")) opt = 3;
    for (int k = 0; k < 2; k++) {
        for (uint32_t i = 0; i < n; i++) {
            if (have[i] == want[opt][k]) return want[opt][k];
        }
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

static int create_swapchain(void) {
    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_cvk.gpu, g_cvk.surface, &caps);
    int pw = 1280, ph = 720;
    SDL_GetWindowSizeInPixels(g_cvk.window, &pw, &ph);
    VkExtent2D ext = {(uint32_t)pw, (uint32_t)ph};
    if (caps.currentExtent.width != UINT32_MAX) ext = caps.currentExtent;
    if (ext.width == 0 || ext.height == 0) return 0;      /* minimised: try again at the next present */
    VkSurfaceFormatKHR sf = pick_surface_format();
    uint32_t count = caps.minImageCount + 1;
    if (caps.maxImageCount && count > caps.maxImageCount) count = caps.maxImageCount;
    VkSwapchainCreateInfoKHR ci = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = g_cvk.surface,
        .minImageCount = count,
        .imageFormat = sf.format,
        .imageColorSpace = sf.colorSpace,
        .imageExtent = ext,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                      (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT),   /* TRANSFER_SRC: window captures */
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .presentMode = (g_present_mode = present_mode()),
        .clipped = VK_TRUE,
        .oldSwapchain = g_cvk.swapchain,
    };
    VkSwapchainKHR sc;
    if (vkCreateSwapchainKHR(g_cvk.dev, &ci, NULL, &sc) != VK_SUCCESS) {
        LOG_E("CVK", "vkCreateSwapchainKHR failed (%ux%u)", ext.width, ext.height);
        return 0;
    }
    destroy_swapchain();
    g_cvk.swapchain = sc;
    g_cvk.sc_format = sf.format;
    g_cvk.sc_extent = ext;
    g_cvk.sc_count = 8;
    vkGetSwapchainImagesKHR(g_cvk.dev, sc, &g_cvk.sc_count, g_cvk.sc_images);
    for (uint32_t i = 0; i < g_cvk.sc_count; i++) {                     /* for the post-processing passes */
        VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = g_cvk.sc_images[i],
                                    .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = sf.format,
                                    .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        vkCreateImageView(g_cvk.dev, &vi, NULL, &g_cvk.sc_views[i]);
    }
    LOG_I("CVK", "swapchain %ux%u, present mode %d (graphics.ini vsync %d)", ext.width, ext.height, (int)ci.presentMode,
          gfx_options()->present);
    return 1;
}

int cvk_swap_init(void) {
    if (!SDL_Vulkan_CreateSurface(g_cvk.window, g_cvk.inst, NULL, &g_cvk.surface)) {
        LOG_E("CVK", "SDL_Vulkan_CreateSurface failed: %s", SDL_GetError());
        return 0;
    }
    VkSemaphoreCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
    vkCreateSemaphore(g_cvk.dev, &si, NULL, &g_cvk.sem_acquired);
    vkCreateSemaphore(g_cvk.dev, &si, NULL, &g_cvk.sem_done);
    vkCreateFence(g_cvk.dev, &fi, NULL, &g_cvk.present_fence);
    return create_swapchain();
}

static void sc_barrier(VkCommandBuffer cmd, VkImage img, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        .oldLayout = from,
        .newLayout = to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = img,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL,
                         1, &b);
}

/* The PC menu's panel (the hint over the picture, the menu alone) into dst, which is in TRANSFER_DST layout. */
static void record_panel(VkCommandBuffer cmd, VkImage dst) {
    PcmVk pv = {g_cvk.gpu, g_cvk.dev, g_cvk.queue};
    pcmenu_vk_record(&pv, cmd, dst, g_cvk.sc_extent);
}

/* The menu with the game held: nothing of the game is drawn, the panel fills the window. */
static void record_menu(VkCommandBuffer cmd, VkImage dst) {
    sc_barrier(cmd, dst, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    record_panel(cmd, dst);
    sc_barrier(cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
}

/* Over the game's picture: the PC menu's hint and the info overlay. `from` is the layout the picture left dst in: both are
 * blitted in TRANSFER_DST, so the post path's (PRESENT_SRC) goes there and back. Nothing to show: nothing recorded. */
static void record_extras(VkCommandBuffer cmd, VkImage dst, VkImageLayout from, VkExtent2D tex) {
    CvkOverlay ov;
    int overlay = cvk_stats_overlay(tex, g_cvk.sc_extent, &ov), hint = pcmenu_kind() == 2;
    if (!overlay && !hint) return;
    PcmVk pv = {g_cvk.gpu, g_cvk.dev, g_cvk.queue};
    if (from != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) sc_barrier(cmd, dst, from, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (hint) pcmenu_vk_record(&pv, cmd, dst, g_cvk.sc_extent);
    if (overlay) {
        PcmOverlay po = {ov.bgra, ov.w, ov.h, ov.x, ov.y, ov.gen};
        pcmenu_vk_overlay(&pv, cmd, dst, g_cvk.sc_extent, &po);
    }
    if (from != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) sc_barrier(cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, from);
}

static void record_blit(VkCommandBuffer cmd, CvkTex *t, uint32_t idx) {
    VkImage dst = g_cvk.sc_images[idx];
    sc_barrier(cmd, dst, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (cvk_prep_record(cmd, dst, g_cvk.sc_extent)) {           /* the shader preparation screen instead of the game */
        sc_barrier(cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        return;
    }
    VkExtent2D se = {(uint32_t)t->iw, (uint32_t)t->ih};
    cvk_stats_shown_frame();
    if (cvk_post_wanted() && g_cvk.sc_views[idx]) {           /* filters, anti-aliasing (cvk_post.c) */
        cvk_post_present(cmd, t, idx);
        record_extras(cmd, g_cvk.sc_images[idx], VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, se);
        return;
    }
    cvk_tex_layout(cmd, t, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    cvk_scale_present(cmd, t->image, se, dst, g_cvk.sc_extent);  /* the upscaler of graphics.ini (cvk_scale.c) */
    record_extras(cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, se);      /* the PC menu's hint and the info overlay, when shown */
    sc_barrier(cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
}

static CvkTex *g_last_tex;                          /* the game's window texture as last presented: the PC menu's backdrop */

/* One acquire / record / submit / present, with g_cvk.lock held; t == NULL: the PC menu alone (no game picture). */
static void present_image(CvkTex *t) {
    if (!g_cvk.swapchain && !create_swapchain()) return;
    vkWaitForFences(g_cvk.dev, 1, &g_cvk.present_fence, VK_TRUE, UINT64_MAX);
    uint32_t idx = 0;
    VkResult r = vkAcquireNextImageKHR(g_cvk.dev, g_cvk.swapchain, UINT64_MAX, g_cvk.sem_acquired, VK_NULL_HANDLE, &idx);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        create_swapchain();
        return;
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
        LOG_W("CVK", "vkAcquireNextImageKHR: %d", (int)r);
        return;
    }
    vkResetFences(g_cvk.dev, 1, &g_cvk.present_fence);
    VkCommandBuffer cmd = g_cvk.present_cmd;
    vkResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(cmd, &bi);
    if (t) record_blit(cmd, t, idx); else record_menu(cmd, g_cvk.sc_images[idx]);
    vkEndCommandBuffer(cmd);
    VkPipelineStageFlags wait = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;     /* a blit or the post-processing passes */
    VkSubmitInfo si = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &g_cvk.sem_acquired,
        .pWaitDstStageMask = &wait,
        .commandBufferCount = 1,
        .pCommandBuffers = &cmd,
        .signalSemaphoreCount = 1,
        .pSignalSemaphores = &g_cvk.sem_done,
    };
    vkQueueSubmit(g_cvk.queue, 1, &si, g_cvk.present_fence);
    cvk_diag_window(g_cvk.sc_images[idx], g_cvk.sc_extent, g_cvk.sc_format);   /* CEREZA_SHOT_WINDOW: the picture as shown */
    VkPresentInfoKHR pi = {
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &g_cvk.sem_done,
        .swapchainCount = 1,
        .pSwapchains = &g_cvk.swapchain,
        .pImageIndices = &idx,
    };
    r = vkQueuePresentKHR(g_cvk.queue, &pi);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) create_swapchain();
}

int display_interval_effective(void);                /* display.c */
void cvk_diag_generated(int on);                     /* cvk_diag.c: name captures of the generated picture apart */

static int is_fifo_mode(void) {
    return g_present_mode == VK_PRESENT_MODE_FIFO_KHR || g_present_mode == VK_PRESENT_MODE_FIFO_RELAXED_KHR;
}

/* Frame generation (cvk_fg.c): presents an interpolated picture before each real frame at any frame rate. */
static int fg_wanted(void) {
    return cvk_fg_active();
}

int cvk_swap_fg_state(void) {
    if (!gfx_options()->frame_gen) return CVK_FGS_OFF;
    if (!cvk_fg_active()) return CVK_FGS_PAUSED;
    return CVK_FGS_ON;
}

static pthread_mutex_t g_fg_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_fg_cv, g_fg_done_cv = PTHREAD_COND_INITIALIZER;
static pthread_once_t g_fg_once = PTHREAD_ONCE_INIT;
static CvkTex *g_fg_tex;
static uint64_t g_fg_target_ns;
static int g_fg_pending, g_fg_flush_req;

static void *fg_present_worker(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_fg_lock);
        while (!g_fg_pending) pthread_cond_wait(&g_fg_cv, &g_fg_lock);
        while (g_fg_pending && !g_fg_flush_req) {
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            uint64_t now_ns = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
            if (now_ns >= g_fg_target_ns) break;
            ts.tv_sec = (time_t)(g_fg_target_ns / 1000000000ull);
            ts.tv_nsec = (long)(g_fg_target_ns % 1000000000ull);
            pthread_cond_timedwait(&g_fg_cv, &g_fg_lock, &ts);
        }
        CvkTex *tex = g_fg_tex;
        pthread_mutex_unlock(&g_fg_lock);

        if (tex) {
            pthread_mutex_lock(&g_cvk.lock);
            if (g_cvk.swapchain) present_image(tex);
            pthread_mutex_unlock(&g_cvk.lock);
        }

        pthread_mutex_lock(&g_fg_lock);
        g_fg_tex = NULL;
        g_fg_pending = 0;
        pthread_cond_broadcast(&g_fg_done_cv);
        pthread_mutex_unlock(&g_fg_lock);
    }
    return NULL;
}

static void fg_worker_init(void) {
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&g_fg_cv, &attr);
    pthread_condattr_destroy(&attr);
    pthread_t th;
    if (pthread_create(&th, NULL, fg_present_worker, NULL) == 0) pthread_detach(th);
}

void cvk_swap_flush(void) {
    pthread_mutex_lock(&g_fg_lock);
    if (g_fg_pending) {
        g_fg_flush_req = 1;
        pthread_cond_signal(&g_fg_cv);
        while (g_fg_pending) pthread_cond_wait(&g_fg_done_cv, &g_fg_lock);
        g_fg_flush_req = 0;
    }
    pthread_mutex_unlock(&g_fg_lock);
}

/* the real frame half the game's measured frame interval after the generated one (cvk_fg.c keeps its average): the
 * period of frame_rate was wrong whenever the game runs slower than it (11 ms frames at 120: the real picture went out
 * 0.08 ms after the generated one, and MAILBOX threw the generated one away every time) */
static uint64_t fg_target_time_ns(double *out_wait_ms) {
    double wait_ms = cvk_fg_half_wait_ms();
    *out_wait_ms = wait_ms;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t ns = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
    return ns + (uint64_t)(wait_ms * 1e6);
}

/* Called with g_cvk.lock held (cvk_obj.c queue_present). */
void cvk_swap_present(CvkTex *t) {
    if (!t || !cvk_tex_image(t)) return;
    g_last_tex = t;
    cvk_stats_game_frame();
    CvkTex *mid = NULL;
    if (fg_wanted() && cvk_fg_step(t, &mid)) {
        double wait_ms = 0.0;
        uint64_t target_ns = fg_target_time_ns(&wait_ms);      /* from now: presenting it can wait a few ms */
        cvk_diag_generated(1);
        present_image(mid);
        cvk_diag_generated(0);
        if (!is_fifo_mode()) {
            if (wait_ms >= 0.5) {
                pthread_once(&g_fg_once, fg_worker_init);
                pthread_mutex_lock(&g_fg_lock);
                g_fg_tex = t;
                g_fg_target_ns = target_ns;
                g_fg_pending = 1;
                pthread_cond_signal(&g_fg_cv);
                pthread_mutex_unlock(&g_fg_lock);
                return;
            }
        }
    }
    present_image(t);
}

/* The PC menu is open and the game is held, so nothing of the game presents: pcmenu's menu thread asks for the panel
 * alone, about 60 times a second (nvn_front_post_pcmenu). 1 = presented. */
int cvk_swap_present_menu(void) {
    int work = pcmenu_take_work();                  /* first: it frees the menu thread's job slot, or it never posts again */
    cvk_swap_flush();
    pthread_mutex_lock(&g_cvk.lock);
    if ((work & 2) && g_cvk.swapchain) create_swapchain();     /* vsync changed in the menu: the new present mode */
    if (pcmenu_wants_backdrop()) {                  /* the menu just opened: the game's last picture, for its left side */
        uint8_t *px = NULL;
        int w = 0, h = 0, ok = g_last_tex && cvk_tex_image(g_last_tex) && cvk_diag_read_window(g_last_tex, &px, &w, &h);
        pcmenu_set_backdrop(ok ? px : NULL, w, h);
        free(px);
    }
    int shown = g_cvk.swapchain && pcmenu_kind() == 1;
    if (shown) present_image(NULL);
    pthread_mutex_unlock(&g_cvk.lock);
    return shown;
}
