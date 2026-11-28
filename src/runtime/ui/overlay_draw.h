/*
 * CerezaPC — the info overlay's box: a few lines of text on a dark ground, drawn on the CPU (BGRA).
 * Linux First: POSIX / C11. Budget: <= 120 lines (contract).
 *
 * The engine (cvk_stats.c) says what to show; this draws it with the same font as the PC menu and the engine copies
 * the pixels over the game's picture (pcmenu_vk_overlay). Only ASCII is drawn: anything else shows as '?'.
 */
#pragma once

#include <stdint.h>

typedef struct {
    const char *label;      /* dim, left; NULL on the heading line */
    const char *value;      /* bright, in a column of its own; the heading is drawn larger */
} OverlayLine;

/*
 * Draws the box for `n` lines (the first is the heading) at `scale` (1 = a 720p window) into *px, which is grown with
 * realloc as needed; *w and *h get its size. Returns 1 on success, 0 if the font or the memory is not there.
 */
int overlay_draw(const OverlayLine *lines, int n, float scale, uint8_t **px, int *w, int *h);
