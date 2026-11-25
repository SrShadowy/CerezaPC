/*
 * CerezaPC cvk — the constants of AMD FSR 1 (EASU upscale, RCAS sharpen), from the headers' own CPU code
 * (third_party/ffx_fsr1, MIT), so the shaders get exactly what AMD's reference computes.
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>                 /* abs, labs: used by ffx_a.h on the CPU */
#include <string.h>

#define A_CPU 1
#include "../third_party/ffx_fsr1/ffx_a.h"
#include "../third_party/ffx_fsr1/ffx_fsr1.h"

/* in: the picture's size; out: the rectangle it is drawn into */
void cvk_fsr_easu_con(uint32_t con[16], float in_w, float in_h, float out_w, float out_h) {
    FsrEasuCon(con, con + 4, con + 8, con + 12, in_w, in_h, in_w, in_h, out_w, out_h);
}

/* sharpness 0 .. 1 (graphics.ini sharpness / 100): FSR's "stops" 2 (soft) .. 0 (sharpest) */
void cvk_fsr_rcas_con(uint32_t con[16], float sharpness) {
    memset(con, 0, 16 * sizeof con[0]);
    if (sharpness < 0) sharpness = 0;
    if (sharpness > 1) sharpness = 1;
    FsrRcasCon(con, 2.0f * (1.0f - sharpness));
}
