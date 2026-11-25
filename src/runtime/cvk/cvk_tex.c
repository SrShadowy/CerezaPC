/*
 * CerezaPC cvk — NVN texture objects and their Vulkan images.
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * The texture's guest layout comes from tex_layout() (tex_swizzle.c: block-linear rules + the packaged layout of the
 * builder). The game sized its storage with the NVN SDK's own code (nvnTextureBuilderGetStorageSize, nvn_sdk.c); every
 * texture whose tex_layout size differs from the SDK's is counted (cvk_report) so a rule mismatch shows at once.
 * The Vulkan image is made at the first use that needs it (render target, present; uploads in M2).
 */
#include <stdlib.h>
#include <string.h>

#include "cvk_internal.h"
#include "nvn_sdk.h"
#include "tex_decode.h"

typedef struct {
    CvkTex t;
    TexLayout L;
} CvkTexObj;

static long g_tex_made, g_tex_size_mismatch, g_img_made, g_img_failed;

CvkTex *cvk_tex_of(uint64_t guest) {
    return (CvkTex *)nvn_hobj(guest, CVK_K_TEX);
}

static uint64_t pool_base(uint64_t pool) {
    uint64_t mem = 0, size = 0;
    if (pool >= 0x1000 && nvn_pool_range(pool, &mem, &size)) return mem;
    return pool >= 0x1000 ? rd64(pool) : 0;
}

static void tex_initialize(Ctx *c) {
    CvkTexObj *o = nvn_hnew(A0, CVK_K_TEX, sizeof(CvkTexObj));
    const NvnVkTexBuilder *b = A1 >= 0x1000 ? (const NvnVkTexBuilder *)(uintptr_t)A1 : NULL;
    if (!b) {
        RET(0);
        return;
    }
    CvkTex *t = &o->t;
    t->b = *b;
    t->width = b->width > 0 ? b->width : 1;
    t->height = b->height > 0 ? b->height : 1;
    t->depth = b->depth > 0 ? b->depth : 1;
    t->levels = b->levels > 0 ? b->levels : 1;
    t->format = b->format;
    t->target = b->target;
    t->samples = b->samples > 0 ? b->samples : 1;
    t->dsmode = b->dsmode;
    t->flags = b->flags;
    memcpy(t->swz, b->swz, 4);
    int bh = b->has_layout ? (b->layout[0] & 7) : -1;
    int bw = b->has_layout ? b->layout[1] : 0;
    tex_layout(&o->L, t->target, t->format, t->width, t->height, t->depth, t->levels, t->flags,
               b->stride > 0 ? (size_t)b->stride : 0, bh, bw);
    t->stride = o->L.linear ? (uint32_t)o->L.stride : 0;
    t->size = o->L.size;
    t->addr = b->pool ? pool_base(b->pool) + b->offset : 0;
    if (b->packaged >= 0x1000 && t->addr && b->packaged != t->addr && t->size) {
        memcpy((void *)(uintptr_t)t->addr, (const void *)(uintptr_t)b->packaged, (size_t)t->size);   /* the packaged texels */
    }
    NvnSdkTexBuilder r;
    memset(&r, 0, sizeof r);
    r.flags = (uint32_t)b->flags; r.target = (uint32_t)b->target; r.width = (uint32_t)b->width;
    r.height = (uint32_t)b->height; r.depth = (uint32_t)b->depth; r.levels = (uint32_t)b->levels;
    r.format = (uint32_t)b->format; r.samples = (uint32_t)b->samples; r.stride = (uint32_t)b->stride;
    r.has_layout = (uint32_t)b->has_layout;
    memcpy(&r.layout, b->layout, 4);
    uint64_t sdk = nvn_sdk_texture_storage_size(c, &r);
    uint64_t padded = (t->size + 0xffffu) & ~(uint64_t)0xffffu;   /* the SDK rounds storage to 64 KiB pages */
    if (sdk && sdk != t->size && sdk != padded) {
        if (g_tex_size_mismatch++ < 8)
            LOG_W("CVK", "texture %dx%dx%d fmt 0x%x levels %d: layout %llu bytes, NVN SDK %llu", t->width, t->height,
                  t->depth, t->format, t->levels, (unsigned long long)t->size, (unsigned long long)sdk);
    }
    g_tex_made++;
    RET(1);
}

static VkImageUsageFlags usage_for(VkFormat f, VkImageAspectFlags aspect) {
    VkFormatProperties p;
    vkGetPhysicalDeviceFormatProperties(g_cvk.gpu, f, &p);
    VkFormatFeatureFlags have = p.optimalTilingFeatures;
    VkImageUsageFlags u = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (have & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) u |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (aspect & (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) {
        if (have & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) u |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    } else {
        if (have & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) u |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (have & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) u |= VK_IMAGE_USAGE_STORAGE_BIT;
    }
    return u;
}

static int layers_of(const CvkTex *t) {
    if (t->target == 8) return 6;                            /* cube */
    if (t->target == 9) return t->depth * 6;                 /* cube array */
    if (t->target == 3 || t->target == 4 || t->target == 6) return t->depth;   /* 1D array, 2D array, 2D MS array */
    return 1;
}

int cvk_tex_image(CvkTex *t) {
    if (!t) return 0;
    if (t->image) return 1;
    VkFormat f = cvk_vkformat(t->format);
    if (f == VK_FORMAT_UNDEFINED) {
        if (g_img_failed++ < 8) LOG_W("CVK", "texture format 0x%x has no Vulkan format yet", t->format);
        return 0;
    }
    t->vkformat = f;
    t->aspect = cvk_aspect(f);
    int layers = layers_of(t);
    VkImageCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .flags = (t->target == 8 || t->target == 9) ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0,
        .imageType = t->target == 2 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D,
        .format = f,
        .extent = {(uint32_t)t->width, (uint32_t)t->height, t->target == 2 ? (uint32_t)t->depth : 1u},
        .mipLevels = (uint32_t)t->levels,
        .arrayLayers = (uint32_t)layers,
        .samples = (VkSampleCountFlagBits)t->samples,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage_for(f, t->aspect),
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    if (vkCreateImage(g_cvk.dev, &ci, NULL, &t->image) != VK_SUCCESS) {
        if (g_img_failed++ < 8) LOG_W("CVK", "vkCreateImage %dx%d fmt 0x%x failed", t->width, t->height, t->format);
        t->image = VK_NULL_HANDLE;
        return 0;
    }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(g_cvk.dev, t->image, &req);
    VkMemoryAllocateInfo ai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = cvk_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    if (vkAllocateMemory(g_cvk.dev, &ai, NULL, &t->memory) != VK_SUCCESS) {   /* shortcut: one allocation per image */
        vkDestroyImage(g_cvk.dev, t->image, NULL);
        t->image = VK_NULL_HANDLE;
        g_img_failed++;
        return 0;
    }
    vkBindImageMemory(g_cvk.dev, t->image, t->memory, 0);
    VkImageViewCreateInfo vi = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = t->image,
        .viewType = t->target == 2 ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D,
        .format = f,
        .subresourceRange = {t->aspect, 0, 1, 0, 1},
    };
    vkCreateImageView(g_cvk.dev, &vi, NULL, &t->view);
    t->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    g_img_made++;
    return 1;
}

void cvk_tex_layout(VkCommandBuffer cmd, CvkTex *t, VkImageLayout to) {
    if (!t || !t->image || t->layout == to) return;
    VkImageMemoryBarrier b = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        .oldLayout = t->layout,
        .newLayout = to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = t->image,
        .subresourceRange = {t->aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS},
    };
    /* shortcut: a full barrier per transition; narrowed to the real stages once draws run (M4) */
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL,
                         1, &b);
    t->layout = to;
}

/* ---- the NVN texture queries */
#define TEX_GET(fn, expr) static void fn(Ctx *c) { CvkTex *t = cvk_tex_of(A0); RET(t ? (uint64_t)(expr) : 0); }
TEX_GET(tex_get_width, t->width)
TEX_GET(tex_get_height, t->height)
TEX_GET(tex_get_depth, t->depth)
TEX_GET(tex_get_levels, t->levels)
TEX_GET(tex_get_format, t->format)
TEX_GET(tex_get_target, t->target)
TEX_GET(tex_get_flags, t->flags)
TEX_GET(tex_get_samples, t->samples)
TEX_GET(tex_get_dsmode, t->dsmode)
TEX_GET(tex_get_stride, t->stride)
TEX_GET(tex_get_address, t->addr)
TEX_GET(tex_get_pool, t->b.pool)
TEX_GET(tex_get_offset, t->b.offset)
TEX_GET(tex_get_size, t->size)

static void tex_get_swizzle(Ctx *c) {
    CvkTex *t = cvk_tex_of(A0);
    for (int i = 0; i < 4; i++) {
        if (c->x[1 + i] >= 0x1000) wr32(c->x[1 + i], t ? t->swz[i] : 0);
    }
}

static void tex_nop(Ctx *c) { (void)c; }
static void tex_zero(Ctx *c) { RET(0); }

ImportFn cvk_pick_tex(const char *name) {
    static const struct { const char *n; ImportFn fn; } tab[] = {
        {"nvnTextureInitialize", tex_initialize}, {"nvnTextureFinalize", tex_nop},
        {"nvnTextureGetWidth", tex_get_width}, {"nvnTextureGetHeight", tex_get_height},
        {"nvnTextureGetDepth", tex_get_depth}, {"nvnTextureGetLevels", tex_get_levels},
        {"nvnTextureGetFormat", tex_get_format}, {"nvnTextureGetTarget", tex_get_target},
        {"nvnTextureGetFlags", tex_get_flags}, {"nvnTextureGetSamples", tex_get_samples},
        {"nvnTextureGetDepthStencilMode", tex_get_dsmode}, {"nvnTextureGetStride", tex_get_stride},
        {"nvnTextureGetTextureAddress", tex_get_address}, {"nvnTextureGetMemoryPool", tex_get_pool},
        {"nvnTextureGetMemoryOffset", tex_get_offset}, {"nvnTextureGetStorageSize", tex_get_size},
        {"nvnTextureGetSwizzle", tex_get_swizzle}, {"nvnTextureGetViewOffset", tex_zero},
        {"nvnTextureSetDebugLabel", tex_nop},
    };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++) {
        if (strcmp(name, tab[i].n) == 0) return tab[i].fn;
    }
    return NULL;
}

void cvk_tex_report(FILE *out) {
    fprintf(out, "cvk: textures %ld made (%ld with a layout size other than the NVN SDK's), images %ld made, %ld failed\n",
            g_tex_made, g_tex_size_mismatch, g_img_made, g_img_failed);
}
