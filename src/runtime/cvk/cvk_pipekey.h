/*
 * CerezaPC cvk — the graphics pipeline key, shared by cvk_pipe.c (the pipelines by key), cvk_pipebuild.c (the Vulkan
 * create infos) and cvk_gpl.c (pipeline libraries). Private to cvk.
 * Linux First: POSIX / C11. Budget: <= 120 lines.
 *
 * A key is compared and hashed as bytes: whoever fills one zeroes it first (memset), padding included.
 * A library key (cvk_pipe_lib_key) keeps only the fields its part reads:
 *   vertex input:            vertex attributes and bindings, topology
 *   pre-rasterization:       vertex stage, polygon mode, depth clamp, NVN's -1..1 depth
 *   fragment shader:         fragment stage (none for a depth-only pass)
 *   fragment output:         targets, samples, sample mask, alpha to coverage, blend, write masks, logic op
 */
#ifndef CEREZA_CVK_PIPEKEY_H
#define CEREZA_CVK_PIPEKEY_H

#include "cvk_draw.h"

typedef struct {
    const CvkLayout *lay;           /* the pair's layout (a library key: NULL) */
    const CvkShader *vsh, *fsh;
    VkShaderModule vs, fs;
    uint32_t nattr, nbind;
    VkVertexInputAttributeDescription attr[16];
    VkVertexInputBindingDescription bind[17];
    uint32_t topology, polygon, depth_clamp, clip_neg, samples, a2c, logic_op, ncolor;
    VkFormat color[8], depth, stencil;
    uint8_t blend[8][8];
    uint32_t blend_on, chanmask, sample_mask;
} PipeKey;

enum { CVK_LIB_VI, CVK_LIB_PR, CVK_LIB_FS, CVK_LIB_FO, CVK_LIB_COUNT };

/* cvk_pipebuild.c */
VkPipeline cvk_pipe_build(const PipeKey *k);                                      /* the whole pipeline at once */
void cvk_pipe_lib_key(int part, const PipeKey *k, PipeKey *out);
VkPipeline cvk_pipe_build_lib(int part, const PipeKey *lk, VkPipelineLayout layout);   /* lk: a library key */
VkPipeline cvk_pipe_link(const VkPipeline lib[CVK_LIB_COUNT], VkPipelineLayout layout, int optimize);
void cvk_pipebuild_report(FILE *out);

/* cvk_pipe.c: the layout of one graphics stage alone (a library's: the other stage's sets left out); sh may be NULL
 * for a fragment stage (a depth-only pass) */
const CvkLayout *cvk_layout_lib(const CvkShader *sh, int stage);
int cvk_pipe_clip_neg(void);                                                      /* the key's clip_neg now */

/* cvk_gpl.c: the pipeline of a key from libraries. 1: made now (fast link; *slot and *state set, the optimized link
 * replaces *slot later), 0: made by a pipeline worker (it sets *slot and *state), -1: libraries cannot make it (the
 * caller makes the whole pipeline) */
int cvk_gpl_pipeline(const PipeKey *k, VkPipeline *slot, volatile int *state);
void cvk_gpl_report(FILE *out);

#endif /* CEREZA_CVK_PIPEKEY_H */
