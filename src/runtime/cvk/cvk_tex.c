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

static long g_tex_made, g_tex_size_mismatch, g_img_made, g_img_failed;
enum { MEM_ASTC, MEM_BC, MEM_COLOR, MEM_DEPTH, MEM_KINDS };      /* image memory by kind (cvk_tex_report) */
static uint64_t g_img_bytes[MEM_KINDS], g_astc_px;

CvkTex *cvk_tex_of(uint64_t guest) {
    return (CvkTex *)nvn_hobj(guest, CVK_K_TEX);
}

static uint64_t pool_base(uint64_t pool) {
    uint64_t mem = 0, size = 0;
    if (pool >= 0x1000 && nvn_pool_range(pool, &mem, &size)) return mem;
    return pool >= 0x1000 ? rd64(pool) : 0;
}

static void tex_initialize(Ctx *c) {
    CvkTex *t = nvn_hnew(A0, CVK_K_TEX, sizeof(CvkTex));
    const NvnVkTexBuilder *b = A1 >= 0x1000 ? (const NvnVkTexBuilder *)(uintptr_t)A1 : NULL;
    if (!b) {
        RET(0);
        return;
    }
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
    tex_layout(&t->L, t->target, t->format, t->width, t->height, t->depth, t->levels, t->flags,
               b->stride > 0 ? (size_t)b->stride : 0, bh, bw);
    t->stride = t->L.linear ? (uint32_t)t->L.stride : 0;
    t->size = t->L.size;
    t->addr = b->pool ? pool_base(b->pool) + b->offset : 0;
    NvnSdkTexBuilder r;
    memset(&r, 0, sizeof r);
    r.flags = (uint32_t)b->flags; r.target = (uint32_t)b->target; r.width = (uint32_t)b->width;
    r.height = (uint32_t)b->height; r.depth = (uint32_t)b->depth; r.levels = (uint32_t)b->levels;
    r.format = (uint32_t)b->format; r.samples = (uint32_t)b->samples; r.stride = (uint32_t)b->stride;
    r.has_layout = (uint32_t)b->has_layout;
    memcpy(&r.layout, b->layout, 4);
    /* The SDK's size is the storage the game reserved: tex_layout's data_size (a single layer is not padded to a whole
     * level-0 block), sometimes rounded up to 64 KiB pages. Any other value means a layout rule differs. */
    uint64_t sdk = nvn_sdk_texture_storage_size(c, &r);
    uint64_t data = t->L.data_size, padded = (data + 0xffffu) & ~(uint64_t)0xffffu;
    if (sdk && sdk != data && sdk != padded && sdk != t->size) {
        if (g_tex_size_mismatch++ < 8)
            LOG_W("CVK", "texture %dx%dx%d fmt 0x%x levels %d: layout %llu bytes, NVN SDK %llu", t->width, t->height,
                  t->depth, t->format, t->levels, (unsigned long long)data, (unsigned long long)sdk);
    }
    if (sdk) t->size = sdk;
    if (b->packaged >= 0x1000 && t->addr && b->packaged != t->addr && data) {
        memcpy((void *)(uintptr_t)t->addr, (const void *)(uintptr_t)b->packaged, (size_t)data);   /* the packaged texels */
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

static VkImageType image_type(int target) {
    if (target == 0 || target == 3) return VK_IMAGE_TYPE_1D;                 /* 1D, 1D array */
    return target == 2 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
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
    if (t->scale <= 0) t->scale = 1.0f;
    t->iw = t->scale == 1.0f ? t->width : (int)((float)t->width * t->scale + 0.5f);
    t->ih = t->scale == 1.0f ? t->height : (int)((float)t->height * t->scale + 0.5f);
    int layers = layers_of(t);
    VkImageCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .flags = ((t->target == 8 || t->target == 9) ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0) |
                 (t->aspect == VK_IMAGE_ASPECT_COLOR_BIT ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0),   /* views of another format */   /* views of another format */
        .imageType = image_type(t->target),
        .format = f,
        .extent = {(uint32_t)t->iw, (uint32_t)t->ih, t->target == 2 ? (uint32_t)t->depth : 1u},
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
    const TexFormat *tf = tex_format(t->format);
    int kind = t->aspect != VK_IMAGE_ASPECT_COLOR_BIT ? MEM_DEPTH : !tf || !tf->compressed ? MEM_COLOR
             : tf->codec == TEX_CODEC_ASTC ? MEM_ASTC : MEM_BC;
    g_img_bytes[kind] += req.size;
    if (kind == MEM_ASTC) g_astc_px += req.size / 4;            /* RGBA8: 4 bytes per texel, levels included */
    VkImageViewCreateInfo vi = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = t->image,
        .viewType = image_type(t->target) == VK_IMAGE_TYPE_1D ? VK_IMAGE_VIEW_TYPE_1D
                  : image_type(t->target) == VK_IMAGE_TYPE_3D ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D,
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

/* ---- sampled views (lesson 3: a depth-stencil texture in STENCIL mode is read through its stencil aspect) */
static VkImageViewType view_type(int target) {
    static const VkImageViewType m[10] = {
        VK_IMAGE_VIEW_TYPE_1D, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_VIEW_TYPE_3D, VK_IMAGE_VIEW_TYPE_1D_ARRAY,
        VK_IMAGE_VIEW_TYPE_2D_ARRAY, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D_ARRAY, VK_IMAGE_VIEW_TYPE_2D,
        VK_IMAGE_VIEW_TYPE_CUBE, VK_IMAGE_VIEW_TYPE_CUBE_ARRAY};
    return target >= 0 && target < 10 ? m[target] : VK_IMAGE_VIEW_TYPE_2D;
}

static VkComponentSwizzle swizzle(uint8_t nvn) {        /* NVN 0 zero 1 one 2 R 3 G 4 B 5 A = Vulkan's values - 1 */
    return nvn <= 5 ? (VkComponentSwizzle)(nvn + 1) : VK_COMPONENT_SWIZZLE_IDENTITY;
}

/* the view's format: the NVN format asked for when its texel size matches the image's, else the image's own */
static VkFormat view_format(const CvkTex *t, int nf) {
    if (nf == t->format || t->aspect != VK_IMAGE_ASPECT_COLOR_BIT) return t->vkformat;
    const TexFormat *a = tex_format(nf), *b = tex_format(t->format);
    VkFormat f = cvk_vkformat(nf);
    if (!a || !b || f == VK_FORMAT_UNDEFINED || a->bpb != b->bpb || a->compressed != b->compressed) return t->vkformat;
    return f;
}

static long g_view_failed, g_view_evicted;

/* one view per distinct (type, format, aspect, swizzle, levels, layers), kept with the texture */
static VkImageView make_view(CvkTex *t, VkImageViewType type, VkFormat f, VkImageAspectFlags aspect, const uint8_t *sw,
                             int l0, int nl, int a0, int na) {
    uint64_t key = (uint64_t)(f & 0xff) | (uint64_t)type << 8 | (uint64_t)(aspect & 7) << 11 | (uint64_t)(sw[0] & 7) << 14 |
                   (uint64_t)(sw[1] & 7) << 17 | (uint64_t)(sw[2] & 7) << 20 | (uint64_t)(sw[3] & 7) << 23 |
                   (uint64_t)(l0 & 15) << 26 | (uint64_t)(nl & 31) << 30 | (uint64_t)(a0 & 4095) << 35 |
                   (uint64_t)(na & 4095) << 47 | 1ull << 63;
    for (int i = 0; i < t->nviews; i++) {
        if (t->vkey[i] == key) return t->vview[i];
    }
    VkImageViewCreateInfo vi = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = t->image,
        .viewType = type,
        .format = f,
        .components = {swizzle(sw[0]), swizzle(sw[1]), swizzle(sw[2]), swizzle(sw[3])},
        .subresourceRange = {aspect, (uint32_t)l0, (uint32_t)nl, (uint32_t)a0, (uint32_t)na},
    };
    VkImageView view = VK_NULL_HANDLE;
    if (vkCreateImageView(g_cvk.dev, &vi, NULL, &view) != VK_SUCCESS) {
        if (g_view_failed++ < 4) LOG_W("CVK", "view of texture fmt 0x%x (view type %d) failed", t->format, (int)type);
        return VK_NULL_HANDLE;
    }
    int slot = CVK_TEX_VIEWS - 1;
    if (t->nviews < CVK_TEX_VIEWS) {
        slot = t->nviews++;
    } else {
        g_view_evicted++;   /* shortcut: the last slot is reused and its old view kept alive (it may be recorded); measure */
    }
    t->vkey[slot] = key;
    t->vview[slot] = view;
    return view;
}

VkImageView cvk_tex_view(CvkTex *t, const NvnVkTexView *v) {
    if (!cvk_tex_image(t)) return VK_NULL_HANDLE;
    int layers = layers_of(t);
    int target = v && (v->set & 0x20) ? v->target : t->target;
    int dsmode = v && (v->set & 0x10) ? v->dsmode : t->dsmode;
    int l0 = v && (v->set & 1) ? v->lvl0 : 0, nl = v && (v->set & 1) ? v->nlvl : t->levels;
    int a0 = v && (v->set & 2) ? v->lay0 : 0, na = v && (v->set & 2) ? v->nlay : layers;
    const uint8_t *sw = v && (v->set & 8) ? v->swz : t->swz;
    if (l0 < 0 || l0 >= t->levels) l0 = 0;
    if (nl < 1 || l0 + nl > t->levels) nl = t->levels - l0;
    if (a0 < 0 || a0 >= layers) a0 = 0;
    if (na < 1 || a0 + na > layers) na = layers - a0;
    VkImageViewType type = view_type(target);
    if (image_type(t->target) == VK_IMAGE_TYPE_3D) type = VK_IMAGE_VIEW_TYPE_3D;
    if (type == VK_IMAGE_VIEW_TYPE_1D || type == VK_IMAGE_VIEW_TYPE_2D || type == VK_IMAGE_VIEW_TYPE_3D) na = 1;
    if (type == VK_IMAGE_VIEW_TYPE_CUBE) na = 6;
    if (type == VK_IMAGE_VIEW_TYPE_CUBE && a0 + na > layers) return VK_NULL_HANDLE;
    VkFormat f = view_format(t, v && (v->set & 4) ? v->format : t->format);
    VkImageAspectFlags aspect = t->aspect;
    if (aspect != VK_IMAGE_ASPECT_COLOR_BIT) {
        int stencil = dsmode == 1 && (aspect & VK_IMAGE_ASPECT_STENCIL_BIT);
        aspect = stencil || !(aspect & VK_IMAGE_ASPECT_DEPTH_BIT) ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
    }
    return make_view(t, type, f, aspect, sw, l0, nl, a0, na);
}

/* the view a pass draws into: one level and one layer of the texture (the game's view says which), all aspects */
VkImageView cvk_tex_attach(CvkTex *t, const NvnVkTexView *v, VkExtent2D *ext, VkFormat *format) {
    static const uint8_t identity[4] = {2, 3, 4, 5};
    if (!t->image) t->scale = cvk_scale_target(t);       /* made here: a render target (cvk_scale.c) */
    if (!cvk_tex_image(t)) return VK_NULL_HANDLE;
    int l0 = v && (v->set & 1) ? v->lvl0 : 0, a0 = v && (v->set & 2) ? v->lay0 : 0;
    if (l0 < 0 || l0 >= t->levels) l0 = 0;
    if (a0 < 0 || a0 >= layers_of(t)) a0 = 0;
    if (image_type(t->target) == VK_IMAGE_TYPE_3D) return VK_NULL_HANDLE;     /* a slice of a 3D image: not drawn into */
    VkFormat f = view_format(t, v && (v->set & 4) ? v->format : t->format);
    ext->width = (uint32_t)(t->iw >> l0 ? t->iw >> l0 : 1);
    ext->height = (uint32_t)(t->ih >> l0 ? t->ih >> l0 : 1);
    *format = f;
    VkImageViewType type = image_type(t->target) == VK_IMAGE_TYPE_1D ? VK_IMAGE_VIEW_TYPE_1D : VK_IMAGE_VIEW_TYPE_2D;
    return make_view(t, type, f, t->aspect, identity, l0, 1, a0, 1);
}

/* a storage image (SULD / SUST): one level, every layer, no swizzle; sRGB is written through its UNORM twin */
VkImageView cvk_tex_storage(CvkTex *t, const NvnVkTexView *v, int kind) {
    static const uint8_t identity[4] = {2, 3, 4, 5};
    static const VkImageViewType vt[6] = {VK_IMAGE_VIEW_TYPE_1D, VK_IMAGE_VIEW_TYPE_1D, VK_IMAGE_VIEW_TYPE_1D_ARRAY,
                                          VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D_ARRAY, VK_IMAGE_VIEW_TYPE_3D};
    if (kind < 0 || kind > 5 || kind == 1 || !cvk_tex_image(t)) return VK_NULL_HANDLE;
    if (t->aspect != VK_IMAGE_ASPECT_COLOR_BIT) return VK_NULL_HANDLE;
    int l0 = v && (v->set & 1) ? v->lvl0 : 0;
    if (l0 < 0 || l0 >= t->levels) l0 = 0;
    int layers = layers_of(t), one = kind == 0 || kind == 3 || kind == 5;
    VkFormat f = t->vkformat == VK_FORMAT_R8G8B8A8_SRGB ? VK_FORMAT_R8G8B8A8_UNORM
               : t->vkformat == VK_FORMAT_B8G8R8A8_SRGB ? VK_FORMAT_B8G8R8A8_UNORM : t->vkformat;
    if ((kind == 5) != (image_type(t->target) == VK_IMAGE_TYPE_3D)) return VK_NULL_HANDLE;
    return make_view(t, vt[kind], f, VK_IMAGE_ASPECT_COLOR_BIT, identity, l0, 1, 0, one ? 1 : layers);
}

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
    uint64_t sum = 0;
    for (int k = 0; k < MEM_KINDS; k++) sum += g_img_bytes[k];
    fprintf(out, "cvk: image memory %llu MiB (images are kept): ASTC decoded to RGBA8 %llu MiB (as BC7 it would be %llu MiB), "
                 "BC %llu MiB, uncompressed color %llu MiB, depth / stencil %llu MiB\n", (unsigned long long)(sum >> 20),
            (unsigned long long)(g_img_bytes[MEM_ASTC] >> 20), (unsigned long long)(g_astc_px >> 20),
            (unsigned long long)(g_img_bytes[MEM_BC] >> 20), (unsigned long long)(g_img_bytes[MEM_COLOR] >> 20),
            (unsigned long long)(g_img_bytes[MEM_DEPTH] >> 20));
    fprintf(out, "cvk: textures %ld made (%ld with a layout size other than the NVN SDK's), images %ld made, %ld failed, "
            "views: %ld failed, %ld evicted\n", g_tex_made, g_tex_size_mismatch, g_img_made, g_img_failed, g_view_failed,
            g_view_evicted);
}
