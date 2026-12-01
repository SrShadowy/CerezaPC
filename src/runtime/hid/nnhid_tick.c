/* nnhid_tick.c: input latch for the whole-tick animation option (WT_INT_STEP).
 *
 * With whole ticks the game logic advances on one presented frame out of several (at 144 fps, about 2 in 5), but
 * the pad is read on every frame. A tap that starts and ends between two logic ticks, or a "just pressed" edge that
 * lands on a frame with step 0, would never be seen by the logic: QTEs miss presses. So the buttons are reported to the
 * game only on tick frames, as everything pressed since the previous tick; between ticks the last report is repeated.
 *
 * shortcut: the flag is the one from this frame's clock hook; if the game polls the pad before the clock in the same
 * frame, the report is one frame early/late (taps are still kept). Revisit if QTE timing feels shifted. */
#include <stdint.h>
#include "nnhid_internal.h"

#define LATCH_PADS 8
#define TICK_OFF  (-1)   /* game_logic_tick: whole-tick mode not running */
#define TICK_NONE   0    /* frame without a logic step */

/* Written by h_frame_clock (src/hooks/hooks_timing.c) once per frame. */
extern volatile int game_logic_tick;

uint64_t nnhid_tick_latch(uint32_t id, uint64_t buttons) {
    static uint64_t pending[LATCH_PADS], held[LATCH_PADS];
    int tick = game_logic_tick;
    if (tick == TICK_OFF || id >= LATCH_PADS) return buttons;
    pending[id] |= buttons;
    if (tick != TICK_NONE) {
        held[id] = pending[id];
        pending[id] = buttons;
    }
    return held[id];
}
