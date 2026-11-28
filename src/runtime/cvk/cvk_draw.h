/*
 * CerezaPC cvk — graphics draws: the state the game binds, as replayed (cvk_exec.c), and the modules that use it.
 * Linux First: POSIX / C11. Budget: <= 120 lines.
 *
 * Recording (cvk_rec.c) turns almost every NVN bind into CVK_OP_SET: "these bytes at this offset of CvkDrawState";
 * a *Deferred bind into CVK_OP_DEFER: "copy this guest memory there when the commands run" (NVN reads it then).
 */
#ifndef CEREZA_CVK_DRAW_H
#define CEREZA_CVK_DRAW_H

#include "cvk_ops.h"
#include "cvk_sh.h"

typedef struct { uint64_t addr, size; } CvkRange;

typedef struct {
    CvkProgram *prog[6];            /* bound per NVN stage (BindProgram's stage bits) */
    uint8_t blend[8][8];            /* NVNblendState per target: target, src, dst, src alpha, dst alpha, op, op alpha */
    uint8_t color[4];               /* NVNcolorState: blend enable bits, logic op, alpha test function */
    uint32_t chanmask;              /* 4 bits per target: R G B A */
    uint8_t poly[4];                /* cull, front face, polygon mode, offset enables (point, line, fill) */
    uint64_t ds;                    /* NVNdepthStencilState bit fields */
    uint8_t ms[24];                 /* multisample: enable, alpha to coverage, ..., samples at [4] */
    uint32_t vattr[16];             /* format | stream << 8 | offset << 14 */
    uint32_t vstream[16][2];        /* stride, divisor */
    CvkRange vb[16];
    CvkRange ubo[6][14];            /* uniform buffer k of stage s: constant buffer 3 + k */
    CvkRange ssbo[6][16];
    uint64_t tex[6][32];            /* texture handles: texture id | sampler id << 20 */
    uint64_t img[6][8];
    float vp[16][4];
    int32_t sc[16][4];
    float dr[16][2];
    float blend_color[4];
    float alpha_ref, line_width;
    uint32_t stencil_ref[2], stencil_mask[2], stencil_vmask[2];
    float poly_offset[3];
    uint32_t depth_clamp, depth_bounds_on, prim_restart_on, prim_restart_index;
    float depth_bounds[2];
    float point_size;
    uint32_t sample_mask, rasterizer_discard, render_off;     /* SetSampleMask, SetRasterizerDiscard, !SetRenderEnable */
    CvkTexPool *tpool;
    CvkSmpPool *spool;
} CvkDrawState;

typedef struct {
    uint32_t mode, index_type;      /* NVNdrawPrimitive; NVNindexType 0 u8 1 u16 2 u32 (indexed only) */
    uint32_t first, count;          /* first vertex (arrays) / index count */
    uint64_t index_addr;            /* 0: not indexed */
    int32_t base_vertex;
    uint32_t base_instance, instances;
    uint64_t indirect;              /* *Indirect: the arguments' guest address, read when the commands run */
} CvkDrawArgs;

void cvk_draw_state_reset(CvkDrawState *s);

ImportFn cvk_pick_rec(const char *name);

enum { CVK_B_CBUF, CVK_B_SSBO, CVK_B_TEX, CVK_B_IMAGE };
typedef struct { uint16_t binding; uint8_t stage, kind, index, smp; } CvkBinding;     /* smp: index in MxOut.smp */
typedef struct CvkLayout {
    const CvkShader *vs, *fs;
    VkPipelineLayout layout;
    VkDescriptorSetLayout set[CVK_SETS];
    int nsets, lib, nb[CVK_SETS];           /* nsets: CVK_SETS graphics, 2 compute; lib: 1 / 2 a stage alone (cvk_gpl.c) */
    uint64_t dyn_mask[CVK_SETS];
    CvkBinding b[CVK_SETS][64];
    struct CvkLayout *next;
} CvkLayout;
typedef struct CvkPipe { VkPipeline pipe; const CvkLayout *lay; } CvkPipe;
typedef struct {
    CvkShader *vs, *fs;
    VkFormat color[8], depth;
    int ncolor, samples;
    uint32_t mode;                  /* NVNdrawPrimitive */
} CvkPipeIn;
const CvkPipe *cvk_pipe_get(const CvkPipeIn *in, const CvkDrawState *s);
const CvkPipe *cvk_pipe_compute(const CvkShader *cs);
const CvkLayout *cvk_layout_get(const CvkShader *vs, const CvkShader *fs);
int cvk_vertex_input(const CvkShader *vs, const CvkDrawState *s, VkVertexInputAttributeDescription *attr, uint32_t *nattr,
                     VkVertexInputBindingDescription *bind, uint32_t *nbind, uint32_t *int_attrs, uint32_t *sint_attrs);
void cvk_pipe_report(FILE *out);

/* cvk_bind.c: the resources of the bound stages (graphics pair or compute), shared by draws and dispatches */
typedef struct CvkPass CvkPass;
typedef struct { CvkTex *t; NvnVkTexView v; int has_v; VkSampler smp; } CvkTexBind;
typedef struct { CvkTexBind tex[6][32], img[6][8]; } CvkBound;
void cvk_bind_resolve(const CvkDrawState *s, int stage, uint32_t tex_mask, uint32_t img_mask, CvkBound *b,
                      uint32_t *int_tex, uint32_t *sint_tex);
void cvk_bind_prepare(VkCommandBuffer cmd, CvkPass *pass, const CvkLayout *l, CvkBound *b);
int cvk_bind_sets(const CvkLayout *l, const CvkDrawState *s, CvkProgram *const prog[6], const CvkShader *const sh[6],
                  CvkBound *b, VkDescriptorSet sets[CVK_SETS], uint32_t *dyn_offs, uint32_t *ndyn);
void cvk_bind_done(const CvkLayout *l, const CvkShader *const sh[6], CvkBound *b);
void cvk_bind_slot(int slot); void cvk_bind_reset_slot(int slot); void cvk_bind_reset(void);
void cvk_bind_report(FILE *out);

/* cvk_draw.c / cvk_comp.c: one draw or dispatch, recorded into the submit's command buffer (cvk_exec.c owns the pass) */
int cvk_draw(VkCommandBuffer cmd, CvkPass *pass, const CvkDrawState *s, const CvkDrawArgs *a);
int cvk_dispatch(VkCommandBuffer cmd, CvkPass *pass, const CvkDrawState *s, const uint32_t groups[3]);
void cvk_comp_report(FILE *out);
/* cvk_xfer.c: copies, clears, downsamples, counters, events (CVK_OP_XFER) */
ImportFn cvk_pick_xfer(const char *name);
void cvk_xfer_run(VkCommandBuffer cmd, CvkPass *pass, const CvkDrawState *s, const void *blob);
void cvk_xfer_report(FILE *out);
void cvk_draw_report(FILE *out);
int cvk_drawtrace_on(void);                                                /* cvk_drawtrace.c: CVK_DRAW_TRACE=1 (RE aid) */
void cvk_drawtrace(const Ctx *c, uint32_t count, uint32_t instances, uint64_t index_addr, uint32_t first);
void cvk_drawtrace_report(FILE *out);

/* cvk_exec.c: the pass, for cvk_draw.c */
int cvk_pass_begin(VkCommandBuffer cmd, CvkPass *pass);                    /* 0: no target bound */
void cvk_pass_end(VkCommandBuffer cmd, CvkPass *pass);
void cvk_pass_formats(const CvkPass *pass, CvkPipeIn *in);
int cvk_pass_uses(const CvkPass *pass, const CvkTex *t);                   /* t is one of the pass's attachments */
VkExtent2D cvk_pass_extent(const CvkPass *pass);
void cvk_pass_scale(const CvkPass *pass, float *sx, float *sy);            /* image / game pixels of the targets */
CvkTex *cvk_pass_target(const CvkPass *pass);
void cvk_draw_submit_begin(void);

#endif /* CEREZA_CVK_DRAW_H */
