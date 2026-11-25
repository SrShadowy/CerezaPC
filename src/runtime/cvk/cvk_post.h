/*
 * CerezaPC cvk — post-processing at present: anti-aliasing (FXAA, SMAA 1x) at the game's resolution, then the scaling
 * filter into the window (nearest, bilinear, the cubic family, Gaussian, Lanczos, area, AMD FSR 1 EASU + RCAS).
 * Linux First: POSIX / C11. Budget: <= 120 lines.
 */
#ifndef CEREZA_CVK_POST_H
#define CEREZA_CVK_POST_H

#include "cvk_internal.h"

enum { CVK_P_SCALE, CVK_P_FXAA, CVK_P_SMAA_EDGE, CVK_P_SMAA_WEIGHT, CVK_P_SMAA_BLEND, CVK_P_EASU, CVK_P_RCAS, CVK_P_COUNT };

/* the push constants of every program (scale.frag's block, FSR's con0..3 + origin) */
typedef struct {
    union {
        struct { float src_size[2], dst_size[2]; int32_t mode; float sharp; } s;
        struct { uint32_t con[16]; float origin[2]; } f;
    };
} CvkPostPC;

/* cvk_post_src.c */
extern const uint8_t cvk_smaa_area[], cvk_smaa_search[];
int cvk_post_nsrc(int prog);                                                 /* sampled images of the program */
VkPipeline cvk_post_pipeline(int prog, VkFormat fmt, VkPipelineLayout layout);

/* cvk_fsr.c */
void cvk_fsr_easu_con(uint32_t con[16], float in_w, float in_h, float out_w, float out_h);
void cvk_fsr_rcas_con(uint32_t con[16], float sharpness);

/* cvk_post.c */
int cvk_post_wanted(void);                     /* 1: a filter or anti-aliasing other than plain bilinear is asked for */
void cvk_post_present(VkCommandBuffer cmd, CvkTex *src, uint32_t sc_index);   /* draws into swapchain image sc_index */
VkRect2D cvk_scale_rect(VkExtent2D se, VkExtent2D de);                       /* cvk_scale.c: the picture's rectangle */
void cvk_post_report(FILE *out);

#endif /* CEREZA_CVK_POST_H */
