/*
 * CerezaPC — presenting the PC menu's pixels (pcmenu.c) on a Vulkan swapchain image.
 * Linux First: POSIX / C11. Budget: <= 120 lines (contract).
 *
 * pcmenu.c draws the settings panel, the pause hint and the first-start screen on the CPU. This is the one place that
 * copies them to the window, for both engines (nvn_vk/, cvk/): each fills a PcmVk with its own handles.
 */
#pragma once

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

/* What pcmenu.c wants shown: 0 nothing, 1 the menu (the game is held: the engine presents it itself, see
 * nvn_front_post_pcmenu), 2 the pause hint (over the game's picture), 3 the first-start screen. */
int pcmenu_kind(void);
