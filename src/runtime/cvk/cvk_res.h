/*
 * CerezaPC cvk — resources: textures and their views, samplers, texel uploads, the write watch.
 * Included by cvk_internal.h (after CvkDevice). Linux First: POSIX / C11. Budget: <= 120 lines.
 */
#ifndef CEREZA_CVK_RES_H
#define CEREZA_CVK_RES_H

#include "tex_decode.h"

#define CVK_TEX_VIEWS 12            /* sampled views kept per texture (cvk_tex_view) */

typedef struct CvkTex {
    NvnVkTexBuilder b;              /* the builder it was made from */
    TexLayout L;                    /* guest layout: levels, layers, block-linear parameters (tex_swizzle.c) */
    uint64_t addr;                  /* guest address of the texels */
    uint64_t size;                  /* bytes of storage, as the NVN SDK computes it */
    int width, height, depth, levels, format, target, samples, dsmode, flags;
    uint32_t stride;
    uint8_t swz[4];
    VkImage image;                  /* one image per texture, made at first use (cvk_tex_image) */
    VkDeviceMemory memory;
    VkImageView view;               /* attachment view: level 0, layer 0 */
    VkFormat vkformat;
    VkImageAspectFlags aspect;
    VkImageLayout layout;
    int iw, ih;                     /* the image's size: width / height times scale */
    float scale;                    /* internal resolution scale of the image (cvk_scale.c); 0 until it is made */
    uint32_t seen, watch_gen;       /* write-watch epoch of the guest texels, and submit last checked (cvk_watch.c) */
    uint8_t filled;                 /* the image holds the texels: uploaded (cvk_up.c) or drawn by the GPU */
    int nviews;
    uint64_t vkey[CVK_TEX_VIEWS];
    VkImageView vview[CVK_TEX_VIEWS];
} CvkTex;

ImportFn cvk_pick_tex(const char *name);
CvkTex *cvk_tex_of(uint64_t guest);
int cvk_tex_image(CvkTex *t);
void cvk_tex_layout(VkCommandBuffer cmd, CvkTex *t, VkImageLayout to);
VkImageView cvk_tex_view(CvkTex *t, const NvnVkTexView *v);     /* a sampled view (v NULL: the whole texture) */
VkImageView cvk_tex_attach(CvkTex *t, const NvnVkTexView *v, VkExtent2D *ext, VkFormat *format);   /* a pass target */
VkImageView cvk_tex_storage(CvkTex *t, const NvnVkTexView *v, int image_type);   /* MxOut.image_type: 0 1D .. 5 3D */
void cvk_tex_report(FILE *out);

/* cvk_up.c: guest texels -> image (deswizzle, ASTC decode), through a staging ring reset after each waited submit */
int cvk_tex_sync(VkCommandBuffer cmd, CvkTex *t);   /* 1: the image holds the current texels */
void cvk_tex_drawn(CvkTex *t);                      /* the GPU wrote the image: CPU writes before this are superseded */
void cvk_up_slot(int slot);
void cvk_up_reset_slot(int slot);
void cvk_up_reset(void);
int cvk_up_kind(const CvkTex *t);                   /* 0 bytes as stored, 1 ASTC decoded to RGBA8, -1 not uploaded */
void cvk_up_report(FILE *out);

/* cvk_texels.c: nvnTextureWrite/ReadTexels(Strided), FlushTexels, InvalidateTexels; rows <-> guest storage */
ImportFn cvk_pick_texels(const char *name);
int cvk_texels_copy(CvkTex *t, const NvnVkTexView *v, const int32_t *region, uint8_t *data, int64_t row_stride,
                    int64_t img_stride, int to_texture);
void cvk_texels_report(FILE *out);
/* cvk_texdiag.c: CVK_DUMP_TEXELS, every WriteTexels listed and its region written as PNG (test tool) */
void cvk_texdiag_write(const CvkTex *t, const int32_t *region, const uint8_t *data, int64_t row_stride);
void cvk_texdiag_reupload(const CvkTex *t, int again);   /* cvk_up.c: first upload, or written again by the CPU */

/* cvk_watch.c: which guest pages the CPU wrote, from the kernel write watch (GetWriteWatch over userfaultfd) */
uint32_t cvk_watch_epoch(void);
int cvk_watch_written(uint64_t addr, uint64_t size, uint32_t since);   /* 1: a page of the range changed after `since` */
void cvk_watch_mark(uint64_t addr, uint64_t size);                     /* written by a path the watch may not see */
int cvk_watch_covers(uint64_t addr, uint64_t size);                     /* the range is in the watched memory */
void cvk_watch_report(FILE *out);

VkSampler cvk_sampler(const NvnVkSamplerParams *p);  /* deduplicated; never destroyed (the game has a few hundred) */
void cvk_smp_report(FILE *out);

/* cvk_buf.c: per-submit copies of guest buffers into a host-visible ring (reset after the submit's wait) */
typedef struct { VkBuffer buf; VkDeviceSize off, size; } CvkSpan;
int cvk_buf_copy(uint64_t addr, uint64_t size, CvkSpan *out);              /* guest range, deduplicated per submit */
int cvk_buf_copy_w(uint64_t addr, uint64_t size, CvkSpan *out);            /* written by a shader: copied back after */
void *cvk_buf_alloc(VkDeviceSize size, CvkSpan *out);                       /* fresh space to fill */
int cvk_buf_dummy(CvkSpan *out);                                           /* 64 KiB of zeros */
void cvk_buf_invalidate(void);                                             /* guest memory changed inside the submit */
void cvk_buf_slot(int slot);
void cvk_buf_reset_slot(int slot);
void cvk_buf_reset(void);
uint32_t cvk_buf_submit_gen(void);
uint32_t cvk_buf_copy_gen(void);
void cvk_buf_report(FILE *out);
void *cvk_buf_persistent(VkDeviceSize cap, VkBuffer *buf);                  /* a host-cached buffer of its own: its map */
/* cvk_bufcache.c: large read-only copies kept across submits while the write watch says they are unchanged */
int cvk_bufcache_get(uint64_t addr, uint64_t size, int slot, uint32_t gen, CvkSpan *out, uint8_t **host);
void cvk_bufcache_slot_done(int slot);
void cvk_bufcache_report(FILE *out);

/* cvk_dummy.c: 1x1 stand-ins for a texture slot the game left empty or bound with another shape */
VkImageView cvk_dummy_view(const char *glsl_type);                        /* MxOut.smp type, e.g. "usampler2DArray" */
VkSampler cvk_dummy_sampler(int shadow);

/* cvk_scale.c: internal resolution scale, the upscaler to the window */
float cvk_scale_factor(void);
int cvk_scale_active(void);
void cvk_scale_screen(int w, int h);                                       /* the game's window texture size */
float cvk_scale_target(const CvkTex *t);                                   /* for a texture made as a render target */
void cvk_scale_present(VkCommandBuffer cmd, VkImage src, VkExtent2D se, VkImage dst, VkExtent2D de);
void cvk_scale_report(FILE *out);

/* cvk_astc.c: ASTC decoded on the GPU from blocks in staging into RGBA8 in staging (0 = not recorded: decode on the CPU) */
int cvk_astc_ready(void);
int cvk_astc_decode(VkCommandBuffer cmd, int fmt, VkBuffer in, VkDeviceSize in_off, VkBuffer out, VkDeviceSize out_off,
                    int w, int h);
void cvk_astc_barrier(VkCommandBuffer cmd);                                /* after the dispatches, before their copies */
void cvk_astc_slot(int slot);
void cvk_astc_reset_slot(int slot);
void cvk_astc_reset(void);
void cvk_astc_report(FILE *out);

VkDescriptorSet cvk_setcache_find(int slot, VkDescriptorSetLayout dsl, uint64_t mask, const void *data, uint32_t nw, uint64_t *out_key);
void cvk_setcache_put(int slot, uint64_t key, VkDescriptorSetLayout dsl, VkDescriptorSet ds, uint64_t mask, const void *data, uint32_t nw);
void cvk_setcache_reset(int slot);
void cvk_setcache_report(long *hits, long *miss);

#endif /* CEREZA_CVK_RES_H */
