/*
 * CerezaPC cvk — NVN samplers -> VkSampler, one per distinct parameter set.
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * NVN enums (the same as the Eden bridge's FillTscEntry): min filter NEAREST, LINEAR, then the four mipmap forms
 * (*_MIPMAP_NEAREST 2-3, *_MIPMAP_LINEAR 4-5); wrap CLAMP, REPEAT, MIRROR_CLAMP, MIRROR_CLAMP_TO_EDGE,
 * MIRROR_CLAMP_TO_BORDER, CLAMP_TO_BORDER, MIRRORED_REPEAT, CLAMP_TO_EDGE; compare functions NEVER = 1 .. ALWAYS = 8.
 * graphics.ini: aniso raises the anisotropy of trilinear samplers, texture_lod_bias is added to mipmapped ones' bias.
 */
#include <math.h>
#include <string.h>

#include "cvk_internal.h"
#include "gfx_options.h"

#define CVK_SAMPLERS 2048

typedef struct { NvnVkSamplerParams p; VkSampler s; } SmpEntry;
static SmpEntry g_smp[CVK_SAMPLERS];
static int g_nsmp;
static long g_failed, g_full;
static pthread_mutex_t g_smp_lock = PTHREAD_MUTEX_INITIALIZER;

static VkSamplerAddressMode wrap_mode(uint8_t w) {
    /* CLAMP (GL_CLAMP: half border, half edge) has no Vulkan mode: edge is the closest; the mirror-once forms are
     * MIRROR_CLAMP_TO_EDGE (border variant: shortcut, edge until a game texture needs the border) */
    VkSamplerAddressMode mirror = g_cvk.has_mirror_clamp ? VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE
                                                         : VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    switch (w) {
    case 1: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case 2: case 3: case 4: return mirror;
    case 5: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    case 6: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    default: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
}

static int uses_border(const NvnVkSamplerParams *p) {
    return p->ws == 5 || p->wt == 5 || p->wr == 5;
}

/* the standard border colour equal to the game's, else -1 (needs the custom border colour extension) */
static int standard_border(const float *b) {
    if (b[0] == 0 && b[1] == 0 && b[2] == 0 && b[3] == 0) return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    if (b[0] == 0 && b[1] == 0 && b[2] == 0 && b[3] == 1) return VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    if (b[0] == 1 && b[1] == 1 && b[2] == 1 && b[3] == 1) return VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    return -1;
}

static VkSampler make(const NvnVkSamplerParams *p) {
    const GfxOptions *o = gfx_options();
    int min = p->min < 6 ? p->min : 1;
    int mipmapped = min >= 2;
    float aniso = p->aniso > 1.0f ? p->aniso : 1.0f;
    /* graphics.ini aniso: only samplers that filter (linear in and between levels); on a NEAREST sampler the GPU would
     * blend a footprint where the game reads one texel (the tonemap's scene read: teal specks on bright edges) */
    if (min == 5 && p->mag == 1 && o->aniso > aniso) aniso = (float)o->aniso;
    if (aniso > g_cvk.props.limits.maxSamplerAnisotropy) aniso = g_cvk.props.limits.maxSamplerAnisotropy;
    VkSamplerCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = p->mag == 0 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR,
        .minFilter = (min & 1) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
        .mipmapMode = min >= 4 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = wrap_mode(p->ws),
        .addressModeV = wrap_mode(p->wt),
        .addressModeW = wrap_mode(p->wr),
        .mipLodBias = p->bias + (mipmapped ? o->texture_lod_bias : 0.0f),
        .anisotropyEnable = aniso > 1.0f,
        .maxAnisotropy = aniso,
        .compareEnable = p->cmode != 0,
        .compareOp = (VkCompareOp)(p->cfunc >= 1 && p->cfunc <= 8 ? p->cfunc - 1 : 1),
        .minLod = p->lodmin,
        .maxLod = mipmapped ? p->lodmax : 0.25f,        /* NEAREST / LINEAR: level 0 only, as NVN */
        .borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK,
    };
    VkSamplerCustomBorderColorCreateInfoEXT cb = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CUSTOM_BORDER_COLOR_CREATE_INFO_EXT};
    if (uses_border(p)) {
        int std = standard_border(p->border);
        if (std >= 0) {
            ci.borderColor = (VkBorderColor)std;
        } else if (g_cvk.has_border) {
            memcpy(cb.customBorderColor.float32, p->border, 16);
            ci.borderColor = VK_BORDER_COLOR_FLOAT_CUSTOM_EXT;
            cb.pNext = ci.pNext;
            ci.pNext = &cb;
        }
    }
    VkSamplerReductionModeCreateInfo rm = {.sType = VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO};
    if (p->reduction == 1 || p->reduction == 2) {
        if (g_cvk.has_minmax) {
            rm.reductionMode = p->reduction == 1 ? VK_SAMPLER_REDUCTION_MODE_MIN : VK_SAMPLER_REDUCTION_MODE_MAX;
            rm.pNext = ci.pNext;
            ci.pNext = &rm;
        }
    }
    if (ci.maxLod < ci.minLod) ci.maxLod = ci.minLod;
    VkSampler s = VK_NULL_HANDLE;
    if (vkCreateSampler(g_cvk.dev, &ci, NULL, &s) != VK_SUCCESS) {
        if (g_failed++ < 4) LOG_W("CVK", "vkCreateSampler failed (min %d mag %d wrap %d/%d/%d)", p->min, p->mag, p->ws,
                                  p->wt, p->wr);
        return VK_NULL_HANDLE;
    }
    return s;
}

/* The parameters as compared: every field, without the padding bytes (they hold whatever the game's stack had). */
static int same(const NvnVkSamplerParams *a, const NvnVkSamplerParams *b) {
    return memcmp(a, b, offsetof(NvnVkSamplerParams, border_kind) + 1) == 0 && a->lod_snap == b->lod_snap;
}

VkSampler cvk_sampler(const NvnVkSamplerParams *p) {
    if (!p || !g_cvk.dev) return VK_NULL_HANDLE;
    pthread_mutex_lock(&g_smp_lock);
    VkSampler s = VK_NULL_HANDLE;
    for (int i = 0; i < g_nsmp; i++) {
        if (same(&g_smp[i].p, p)) {
            s = g_smp[i].s;
            break;
        }
    }
    if (!s) {
        s = make(p);
        if (s && g_nsmp < CVK_SAMPLERS) {
            g_smp[g_nsmp].p = *p;
            g_smp[g_nsmp++].s = s;
        } else if (s) {
            g_full++;                               /* shortcut: past the table a sampler is made at every call */
        }
    }
    pthread_mutex_unlock(&g_smp_lock);
    return s;
}

void cvk_smp_report(FILE *out) {
    fprintf(out, "cvk: samplers %d distinct, %ld failed, %ld past the table\n", g_nsmp, g_failed, g_full);
}
