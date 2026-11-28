/* The button strip of Bayonetta Origins (prompts_cz.c) and the pictures painted into it (prompts_cz_art.c).
 * Linux First: POSIX / C11. Budget: <= 120 lines (contract). */
#ifndef CEREZA_PROMPTS_CZ_H
#define CEREZA_PROMPTS_CZ_H

#include <stdint.h>

#define CZ_W 64
#define CZ_H 2048
#define CZ_PITCH 44                                 /* texels from one cell to the next */

/* s: S x S subsamples of a CELL x CELL picture (prompt_art.h), 1 inside */
void cz_cell_put(uint8_t *lin, int cell, const uint8_t *s);   /* alpha = the picture, RGB = its backing, at the cell's centre */
void cz_hollow(uint8_t *s);                         /* a filled shape with cut-out marks -> its outline with the marks in strokes */
void cz_key(uint8_t *s, const char *name);          /* a key's name in a ring, small enough to sit inside it (then cz_hollow) */
void cz_mouse(uint8_t *s, int button);              /* a mouse in the same ring: 0 none, 1 left, 2 right, 3 wheel (then cz_hollow) */

#endif
