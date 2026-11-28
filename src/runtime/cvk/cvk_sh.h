/*
 * CerezaPC cvk — shaders: Maxwell stages -> GLSL (mx_translate.c, target 1) -> SPIR-V (vk_glslang_shim.c) -> VkShaderModule.
 * Linux First: POSIX / C11. Budget: <= 120 lines.
 *
 * Bindings of NVN stage s (0 vertex 1 fragment 2 geometry 3 tess control 4 tess eval 5 compute), the same in every
 * module so a pipeline layout can hold all of them:
 *   set 0: constant buffer n at 40*s + n (n < 18), storage buffer k at 40*s + 20 + k (k < 16)
 *   set 1: texture unit u at 40*s + u (a second sampler type on the unit: 40*s + 240 + u), image k at 40*s + 32 + k
 * The fragment stage's module is moved to sets 2 and 3 as it is made (its SPIR-V decorations), so each graphics stage
 * has sets of its own (a pipeline library of one stage needs no other stage's sets): CVK_SET_OF(kind, stage).
 */
#ifndef CEREZA_CVK_SH_H
#define CEREZA_CVK_SH_H

#include "cvk_internal.h"
#include "mx_translate.h"

#define CVK_SH_STRIDE 40u
#define CVK_SH_SSBO 20u
#define CVK_SH_IMAGE 32u
#define CVK_SETS 4                                               /* graphics: vertex 0, 1; fragment 2, 3 (compute: 0, 1) */
#define CVK_SET_OF(kind, stage) ((kind) + ((stage) == MX_FRAGMENT ? 2 : 0))    /* kind 0 buffers, 1 textures and images */

enum { CVK_SH_BUILDING = 0, CVK_SH_READY = 1, CVK_SH_FAILED = -1 };

typedef struct CvkShader {
    uint64_t key;                   /* hash of the stage's code, constants, translation inputs and translator */
    int stage;
    volatile int state;             /* CVK_SH_* */
    VkShaderModule module;
    MxOut meta;                     /* what the stage uses (samplers, buffers, attributes); meta.glsl is NULL */
    struct CvkShader *next;
} CvkShader;

/* cvk_shader.c: one module per distinct key, made once (from the disk cache when it has it) */
void cvk_shader_input(MxIn *in, const CvkStage *st, const uint8_t *code, const uint8_t *cdata);
uint64_t cvk_shader_key(const MxIn *in);
CvkShader *cvk_shader_get(uint64_t key, int stage, int *mine);   /* *mine = 1: the caller builds it */
void cvk_shader_build(CvkShader *sh, const MxIn *in);
void cvk_shader_wait(CvkShader *sh);                             /* until it is ready or failed */
CvkShader *cvk_shader_variant(const CvkProgram *p, int s, uint32_t int_attrs, uint32_t sint_attrs, uint32_t int_tex,
                              uint32_t sint_tex, uint32_t force_out);
uint64_t cvk_shader_stamp(void);
const char *cvk_shader_cache_dir(void);
void cvk_shader_report(FILE *out);

/* cvk_varcache.c: persistent draw-time variant index + pre-warm for GPL */
void cvk_varcache_record(uint64_t base_key, int stage, uint32_t int_attrs, uint32_t sint_attrs, uint32_t int_tex,
                         uint32_t sint_tex, uint32_t force_out);
void cvk_varcache_prewarm(uint64_t base_key, int stage, const CvkStage *st, const uint8_t *code, const uint8_t *cdata);
void cvk_varcache_report(FILE *out);

/* cvk_pipeq.c: pipeline workers and the run's pipeline cache; state words: 0 making, 1 made, -1 failed */
VkPipelineCache cvk_pipeq_cache(void);
enum { CVK_PIPEQ_NOW, CVK_PIPEQ_LATER };                         /* NOW is always taken first */
int cvk_pipeq_run(int queue, void (*fn)(void *), void *arg);     /* 0: not queued, the caller makes it itself */
void cvk_gpl_progress(long *done, long *total);                  /* cvk_gpl.c: libraries made ahead, since the start */
void cvk_pipeq_done(volatile int *state, int value);
int cvk_pipeq_wait(volatile int *state, double ms);              /* ms < 0: no limit; returns *state */
void cvk_pipeq_report(FILE *out);
void cvk_pipe_prewarm_compute(const CvkShader *cs);              /* cvk_pipe.c: a shader worker, as the stage is made */
void cvk_gpl_prewarm(const CvkShader *sh);                        /* cvk_gpl.c: the same, for vertex and fragment stages */

/* cvk_shq.c: nvnProgramSetShaders queues the program's stages to worker threads */
void cvk_shq_submit(CvkProgram *p);
int cvk_shq_wait(CvkProgram *p);                                 /* 1: p->sh holds the program's current stages */
void cvk_shq_progress(long *done, long *total);                  /* stages finished / queued since the start */
void cvk_shq_report(FILE *out);

/* cvk_prep.c: the first-start screen (pcmenu.c draws it) shown while a large batch of stages is being made */
int cvk_prep_record(VkCommandBuffer cmd, VkImage dst, VkExtent2D ext);   /* 1: the screen was drawn into dst */

#endif /* CEREZA_CVK_SH_H */
