/*
 * CerezaPC Vulkan Engine — Samplers Management & Cache
 * Extracted from nvn_vk_draw.c for modularity
 * Budget: <= 350 lines. Linux First: Pure POSIX, zero <windows.h> leakage.
 */

#include <sys/stat.h>

/* ---------------------------------------------------------------- samplers (shared by value, never deleted before shutdown) */
static struct {
    SamplerParams p;
    VkSampler s;
} g_smp[2048];
static int g_nsmp;
static VkSampler g_smp_old[4096];
static int g_nsmp_old;
static VkSampler g_smp_default;

static VkSampler sampler_get(const SamplerParams *p) {
    static const VkSamplerAddressMode wrap[8] = {
        VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        VK_SAMPLER_ADDRESS_MODE_REPEAT,
        VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE,
        VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE,
        VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE,
        VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER,
        VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT,
        VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
    };

    for (int i = 0; i < g_nsmp; i++) {
        if (!memcmp(&g_smp[i].p, p, sizeof(*p))) return g_smp[i].s;
    }

    VkSamplerCreateInfo ci = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    VkSamplerCustomBorderColorCreateInfoEXT cb = {VK_STRUCTURE_TYPE_SAMPLER_CUSTOM_BORDER_COLOR_CREATE_INFO_EXT};
    VkSamplerReductionModeCreateInfo red = {VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO};
    int minf = p->min < 6 ? p->min : 1;

    ci.minFilter = (minf & 1) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    ci.magFilter = p->mag ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;

    {
        static int force = -1;
        if (force < 0) {
            const char *e = getenv("WT_VK_FILTER");
            force = !e ? 0 : !strcmp(e, "linear") ? 1 : !strcmp(e, "nearest") ? 2 : 0;
        }
        if (force == 1) {
            ci.minFilter = ci.magFilter = VK_FILTER_LINEAR;
        } else if (force == 2) {
            ci.minFilter = ci.magFilter = VK_FILTER_NEAREST;
        }
    }

    ci.mipmapMode = minf >= 4 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    ci.addressModeU = wrap[p->ws & 7];
    ci.addressModeV = wrap[p->wt & 7];
    ci.addressModeW = wrap[p->wr & 7];
    ci.mipLodBias = p->bias;
    ci.minLod = p->lodmin < 0 ? 0 : p->lodmin;
    ci.maxLod = p->lodmax;

    if (minf < 2) {
        ci.minLod = 0;
        ci.maxLod = 0.25f;
    } else if (gfx_options()->texture_lod_bias != 0.0f) {
        float lim = V.props.limits.maxSamplerLodBias;
        float b = ci.mipLodBias + gfx_options()->texture_lod_bias;
        ci.mipLodBias = b < -lim ? -lim : b > lim ? lim : b;
    }
    if (ci.maxLod < ci.minLod) ci.maxLod = ci.minLod;

    float aniso = p->aniso;
    {
        static LONG64 raised;
        float want = (float)gfx_options()->aniso;
        if (want > aniso && minf >= 4 && p->cmode != 1) {
            aniso = want;
            raised++;
            if (raised == 1 || raised % 100 == 0) {
                printf("nvn_vk: anisotropic_filtering=%d: %lld samplers raised so far (this one from %.0f)\n",
                       gfx_options()->aniso, (long long)raised, p->aniso);
            }
        }
    }

    if (aniso > 1.0f && D.f2.features.samplerAnisotropy) {
        ci.anisotropyEnable = VK_TRUE;
        ci.maxAnisotropy = aniso > V.props.limits.maxSamplerAnisotropy ? V.props.limits.maxSamplerAnisotropy : aniso;
    }
    if (p->cmode == 1) {
        ci.compareEnable = VK_TRUE;
        ci.compareOp = (VkCompareOp)(p->cfunc ? (p->cfunc - 1) & 7 : 7);
    }

    {
        float b[4] = {p->border[0], p->border[1], p->border[2], p->border[3]};
        float mx = b[0] > b[1] ? b[0] : b[1];
        int rgb, al;
        if (b[2] > mx) mx = b[2];
        rgb = (mx >= 0.5f);
        al = (b[3] >= 0.5f);
        if (p->border_kind) {
            int32_t bi[4];
            memcpy(bi, p->border, 16);
            rgb = bi[0] || bi[1] || bi[2];
            al = (bi[3] != 0);
        }
        if (!rgb) {
            ci.borderColor = p->border_kind
                ? (al ? VK_BORDER_COLOR_INT_OPAQUE_BLACK : VK_BORDER_COLOR_INT_TRANSPARENT_BLACK)
                : (al ? VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK);
        } else if (al) {
            ci.borderColor = p->border_kind ? VK_BORDER_COLOR_INT_OPAQUE_WHITE : VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        } else {
            int uses = ((p->ws & 7) == 5 || (p->wt & 7) == 5 || (p->wr & 7) == 5);
            if (uses && !D.has_cbc) {
                nvn_vk_missing("a sampler border colour (1, 1, 1, 0) on a GPU without VK_EXT_custom_border_color");
            }
            if (D.has_cbc) {
                ci.borderColor = p->border_kind ? VK_BORDER_COLOR_INT_CUSTOM_EXT : VK_BORDER_COLOR_FLOAT_CUSTOM_EXT;
                if (p->border_kind) {
                    cb.customBorderColor.int32[0] = cb.customBorderColor.int32[1] = cb.customBorderColor.int32[2] = 1;
                } else {
                    cb.customBorderColor.float32[0] = cb.customBorderColor.float32[1] = cb.customBorderColor.float32[2] = 1.0f;
                }
                cb.pNext = ci.pNext;
                ci.pNext = &cb;
            }
        }
    }

    if (p->reduction == 1 || p->reduction == 2) {
        if (!D.f12.samplerFilterMinmax) {
            nvn_vk_missing("a min / max reduction sampler on a GPU without samplerFilterMinmax");
        } else {
            red.reductionMode = p->reduction == 1 ? VK_SAMPLER_REDUCTION_MODE_MIN : VK_SAMPLER_REDUCTION_MODE_MAX;
            red.pNext = ci.pNext;
            ci.pNext = &red;
        }
    }

    if (p->lod_snap != 0.0f) {
        nvn_vk_missing("a sampler with LOD snap");
    }

    VkSampler s;
    VKC(vkCreateSampler(V.device, &ci, NULL, &s));
    if (g_nsmp == 2048) {
        vkd_fail("more than 2048 distinct samplers");
    }
    g_smp[g_nsmp].p = *p;
    g_smp[g_nsmp++].s = s;
    return s;
}

static void glsl_dump(int serial, int s, uint64_t h, const char *glsl) {
    const char *dir = getenv("WT_VK_GLSLDUMP");
    char path[512];
    if (!dir || !glsl) return;
    mkdir(dir, 0755);
    snprintf(path, sizeof(path), "%s/p%05d_%s_%016llx.glsl", dir, serial, s == 5 ? "cs" : s ? "fs" : "vs", (unsigned long long)h);
    FILE *f = fopen(path, "wb");
    if (f) {
        fputs(glsl, f);
        fclose(f);
    }
}
