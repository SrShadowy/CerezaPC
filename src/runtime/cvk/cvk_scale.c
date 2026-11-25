/*
 * CerezaPC cvk — internal resolution scale (graphics.ini resolution_scale; WT_VK_SCALE wins) and the upscaler that
 * brings the game's picture to the window.
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * What is scaled: a texture made as a render target whose size is the game's screen (its window textures) or a power
 * of two below it (the game's half / quarter / ... targets, odd sizes rounded down). Its image is made scale times as
 * large; textures the CPU fills, and targets of other sizes, keep the game's size. The rest of the work:
 *   - a pass drawing into scaled targets scales its viewports and scissors (cvk_draw.c, cvk_pass_scale);
 *   - fragment stages are translated with MxIn.screen_scale (cvk_shader.c): gl_FragCoord is turned back into the
 *     game's pixels (push constant mx_fcs) and a texelFetch is mapped from the game's texel grid (c2's size table) to
 *     the image's (textureSize);
 *   - a scaled image never takes guest texels (the game only draws into it), cvk_up.c.
 * The upscaler (graphics.ini upscaler): bilinear now; the other modes fall back to it until they exist here. The
 * picture keeps its shape in the window (aspect = keep) or fills it (aspect = stretch).
 */
#include <math.h>
#include <stdlib.h>

#include "cvk_internal.h"
#include "gfx_options.h"

#define CVK_SCALE_MIN 0.25f
#define CVK_SCALE_MAX 3.0f

static float g_scale = -1.0f;
static int g_screen_w, g_screen_h;
static long g_scaled, g_rejected;

float cvk_scale_factor(void) {
    if (g_scale < 0) {
        const char *e = getenv("WT_VK_SCALE");
        float v = e && atof(e) > 0 ? (float)atof(e) : gfx_options()->scale;
        if (v < CVK_SCALE_MIN) v = CVK_SCALE_MIN;
        if (v > CVK_SCALE_MAX) v = CVK_SCALE_MAX;
        if (fabsf(v - 1.0f) < 0.01f) v = 1.0f;
        if (gfx_options()->upscaler) LOG_W("CVK", "upscaler %d is not in cvk yet: bilinear", gfx_options()->upscaler);
        LOG_I("CVK", "internal resolution scale %.2f%s", v, e && atof(e) > 0 ? " (WT_VK_SCALE)" : "");
        g_scale = v;
    }
    return g_scale;
}

int cvk_scale_active(void) {
    return cvk_scale_factor() != 1.0f;
}

void cvk_scale_screen(int w, int h) {
    if (w <= 0 || h <= 0 || (w == g_screen_w && h == g_screen_h)) return;
    g_screen_w = w;
    g_screen_h = h;
    LOG_I("CVK", "the game's screen is %dx%d (its window textures)", w, h);
}

/* the scale of a texture about to get its image as a render target */
float cvk_scale_target(const CvkTex *t) {
    if (!cvk_scale_active() || !g_screen_w || t->samples > 1 || t->target == 2) return 1.0f;
    for (int k = 0; k < 7; k++) {
        if (t->width == g_screen_w >> k && t->height == g_screen_h >> k) {
            g_scaled++;
            return cvk_scale_factor();
        }
    }
    g_rejected++;
    return 1.0f;
}

/* ---- the upscaler: src (the window texture's image, TRANSFER_SRC) into the swapchain image (TRANSFER_DST) */
typedef void (*Upscaler)(VkCommandBuffer cmd, VkImage src, VkExtent2D se, VkImage dst, VkRect2D dr);

static void bilinear(VkCommandBuffer cmd, VkImage src, VkExtent2D se, VkImage dst, VkRect2D dr) {
    VkImageBlit r = {
        .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .srcOffsets = {{0, 0, 0}, {(int32_t)se.width, (int32_t)se.height, 1}},
        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .dstOffsets = {{dr.offset.x, dr.offset.y, 0},
                       {dr.offset.x + (int32_t)dr.extent.width, dr.offset.y + (int32_t)dr.extent.height, 1}},
    };
    vkCmdBlitImage(cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r,
                   VK_FILTER_LINEAR);
}

/* the rectangle of the window the picture fills: all of it (stretch), or the largest one of the picture's shape */
static VkRect2D target_rect(VkExtent2D se, VkExtent2D de) {
    VkRect2D r = {{0, 0}, de};
    if (gfx_options()->aspect_stretch || !se.width || !se.height) return r;
    double sa = (double)se.width / se.height, da = (double)de.width / de.height;
    if (fabs(sa - da) < 0.01) return r;
    if (da > sa) {
        r.extent.width = (uint32_t)(de.height * sa + 0.5);
        r.offset.x = (int32_t)(de.width - r.extent.width) / 2;
    } else {
        r.extent.height = (uint32_t)(de.width / sa + 0.5);
        r.offset.y = (int32_t)(de.height - r.extent.height) / 2;
    }
    return r;
}

void cvk_scale_present(VkCommandBuffer cmd, VkImage src, VkExtent2D se, VkImage dst, VkExtent2D de) {
    static const Upscaler modes[1] = {bilinear};      /* the place of FSR and the others: one entry each */
    VkRect2D dr = target_rect(se, de);
    if (dr.extent.width != de.width || dr.extent.height != de.height) {        /* the bars around the picture */
        VkClearColorValue black = {{0, 0, 0, 1}};
        VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
        VkMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                             .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &b, 0, NULL, 0, NULL);
    }
    modes[0](cmd, src, se, dst, dr);
}

void cvk_scale_report(FILE *out) {
    fprintf(out, "cvk: scale %.2f: %ld targets scaled, %ld of other sizes kept (screen %dx%d)\n", cvk_scale_factor(),
            g_scaled, g_rejected, g_screen_w, g_screen_h);
}
