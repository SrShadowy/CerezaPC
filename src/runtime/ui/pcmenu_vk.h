/*
 * CerezaPC — presenting the PC menu's pixels (pcmenu.c) on a Vulkan swapchain image.
 * Linux First: POSIX / C11. Budget: <= 120 lines (contract).
 *
 * pcmenu.c draws the settings panel, the pause hint and the first-start screen on the CPU. This is the one place that
 * copies them to the window, for both engines (nvn_vk/, cvk/): each fills a PcmVk with its own handles.
 */
#pragma once

#include <stdint.h>
#include <vulkan/vulkan.h>

typedef struct {
    VkPhysicalDevice gpu;
    VkDevice dev;
    VkQueue queue;
} PcmVk;

/*
 * Records the panel (or the hint) into dst, which must be in TRANSFER_DST_OPTIMAL layout and stays in it. The copy covers
 * only the panel's rectangle: the whole window for the menu and the first-start screen, a small box for the hint, so the
 * game's picture drawn before stays around it. Returns 1 if something was copied, 0 if nothing is to be shown.
 * Call it with the engine's present locked and its previous present finished (the staging image is replaced on a resize).
 */
int pcmenu_vk_record(const PcmVk *vk, VkCommandBuffer cmd, VkImage dst, VkExtent2D ext);

/* A box of pixels (BGRA) to put over the game's picture: the info overlay (cvk_stats.c). `gen` changes when the pixels do. */
typedef struct {
    const uint8_t *bgra;
    int w, h, x, y;
    unsigned gen;
} PcmOverlay;

/* Records the box into dst (TRANSFER_DST_OPTIMAL, stays in it) at (x, y). Returns 1 if it was copied. Same rules as above. */
int pcmenu_vk_overlay(const PcmVk *vk, VkCommandBuffer cmd, VkImage dst, VkExtent2D ext, const PcmOverlay *o);

/*
 * pcmenu.c's menu thread posts one job at a time (nvn_front_post_pcmenu) and posts the next only after the engine took
 * it with this: it clears the job and returns what changed in the menu, 1 samplers (unused now), 2 present mode (vsync),
 * 4 resolution scale (cvk reads it once at start: it applies at the next start). Call it at every post, shown or not.
 */
int pcmenu_take_work(void);

/*
 * The menu's left side shows the game's last picture through a veil. While the menu is open and has not taken one
 * (pcmenu_wants_backdrop), the engine reads the picture it presented last and hands it over, BGRA, any size; NULL
 * when it could not be read (the menu then shows its parchment). Call both with the engine's present locked.
 */
int pcmenu_wants_backdrop(void);
void pcmenu_set_backdrop(const uint8_t *bgra, int w, int h);

/* What pcmenu.c wants shown: 0 nothing, 1 the menu (the game is held: the engine presents it itself, see
 * nvn_front_post_pcmenu), 2 the pause hint (over the game's picture), 3 the first-start screen. */
int pcmenu_kind(void);
