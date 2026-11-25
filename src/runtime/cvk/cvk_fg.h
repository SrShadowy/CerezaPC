/*
 * CerezaPC cvk — FSR Frame Generation (Depth + Camera Motion Vectors + Hierarchical Optical Flow + Interpolation).
 * Linux First: POSIX / C11, pure Vulkan compute shaders compiled via glslang. Budget: <= 120 lines.
 */
#ifndef CEREZA_CVK_FG_H
#define CEREZA_CVK_FG_H

#include "cvk_internal.h"

enum { CVK_FG_MV, CVK_FG_COARSE, CVK_FG_FINE, CVK_FG_INTERP, CVK_FG_COUNT };

typedef struct {
    float inv_vp_curr[16];
    float vp_prev[16];
    int32_t size[2];
    float max_mv;
    int32_t pad;
} CvkFgCamUBO;

typedef struct {
    int32_t full_size[2];
    int32_t coarse_size[2];
    int32_t has_cam_mv;
    int32_t pad;
} CvkFgFlowPC;

typedef struct {
    int32_t full_size[2];
    float alpha;
    int32_t pad;
} CvkFgInterpPC;

int cvk_fg_active(void);
void cvk_fg_track_camera(CvkTex *depth, const float ubo0[64]);
int cvk_fg_needs_depth_copy(const CvkTex *depth);
void cvk_fg_copy_depth(VkCommandBuffer cmd, CvkTex *depth);

/* Builds an interpolated frame between prev and curr (into *out_interp); returns 1 when an interpolated frame is ready. */
int cvk_fg_step(CvkTex *curr, CvkTex **out_interp);
double cvk_fg_half_wait_ms(void);
void cvk_fg_report(FILE *out);

/* cvk_fg_src.c: compute shader pipelines & 4x4 matrix math */
VkPipeline cvk_fg_pipeline(int prog, VkPipelineLayout layout);
int cvk_fg_nbind(int prog);
int cvk_fg_invert4x4(const float m[16], float out[16]);
void cvk_fg_transpose4x4(const float src[16], float dst[16]);

#endif /* CEREZA_CVK_FG_H */
