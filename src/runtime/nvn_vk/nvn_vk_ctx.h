/*
 * CerezaPC Vulkan Engine — Render Context & Slot State
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 120 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#pragma once

#include <stdint.h>
#include <vulkan/vulkan.h>
#include "plat.h"

#define NSLOT 8

typedef struct {
    VkCommandBuffer cmd, up;
    VkFence fence;
    VkDescriptorPool pool[16];
    int npool, ipool;
    int pending, up_rec, up_ovl;
    uint64_t serial;
    LONG64 ts_frame;
} Slot;

typedef struct VTex VTex;

static struct {
    Slot slot[NSLOT];
    int cur, recording;
    uint64_t serial, done;
    VkCommandBuffer cmd;

    /* stream ring */
    VkBuffer ring;
    VMem ring_mem;
    uint64_t ring_pos, ring_size;
    uint32_t gen;
    struct {
        uint64_t addr, size, off;
        uint32_t gen;
    } acache[8192];
    VkBuffer zero;
    VMem zero_mem;

    /* pass state */
    int in_pass, pass_w, pass_h;
    int pass_rs;
    float pass_sx, pass_sy;

    /* NVN state */
    TexPool *tpool;
    SamplerPool *spool;
    Prog *prog[6];
    Range ubo[6][16], ssbo[6][32], vbuf[32];
    uint64_t nvn_tex[6][32], c2[6][112];
    uint32_t tex_int[6], tex_sint[6];
    uint32_t patch;
    uint32_t vattr[32];
    int nattr;
    struct { uint32_t stride, divisor; } vstream[32];
    uint64_t ds;
    uint32_t chanmask, sample_mask;
    int sref[2], svmask[2], swmask[2];
    float alpha_ref;
    int alpha_func;
    uint8_t blend[8][8], blend_on, logic, poly[4], ms[24];
    float viewport[4], drange[2], blendc[4];
    float point_size, line_width, polyoff[3];
    int scissor[4];
    int have_viewport, have_scissor;
    int rast_discard, depth_clamp, restart, render_off;
    int dbounds_on;
    float dbounds[2];
    uint64_t nvn_img[6][8];
    int pass_stores;
    int null_w, null_h;
    int ncol;
    TargetRef col[8], depth;
    int have_targets;
    int64_t row_stride, image_stride;
    int dyn_dirty, vi_dirty, dyn3_dirty, dyn3_samples;
    void *pipe_bound;

    /* telemetry counters */
    LONG64 frame_draws, frame_skipped, frame_clears;
    LONG64 pipelines, modules, uploads, upload_bytes;
    LONG64 images, images_live, views, ring_wraps;
    LONG64 feedback, flushes, sets, sets_reused;
    LONG64 tset_collisions, dummy_kind, dispatches;
    LONG64 cb_bytes, cb_syncs, cb_draws, cb_made;
    LONG64 cb_waits, cb_wait_ticks, cb_guest_words;
    LONG64 cb_conflict_words, readbacks;
} R;
