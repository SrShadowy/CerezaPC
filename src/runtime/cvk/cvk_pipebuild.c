/*
 * CerezaPC cvk — graphics pipeline create infos: the whole pipeline at once, or as the four parts of
 * VK_EXT_graphics_pipeline_library (vertex input, pre-rasterization, fragment shader, fragment output) and their link.
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * The pipeline holds what Vulkan 1.3 cannot set per draw: the two modules, vertex input, topology, polygon mode, depth
 * clamp, target formats and samples, blend, write masks, logic op, alpha to coverage, NVN's depth range (-1..1 through
 * VK_EXT_depth_clip_control). Everything else is dynamic state (cvk_draw.c). Orientation (lesson 4 of cvk.h): the
 * viewport is flipped by the draw and NVN's front face is used as it is.
 */
#include <string.h>

#include "cvk_pipekey.h"

typedef struct {
    VkPipelineShaderStageCreateInfo st[2];
    VkPipelineVertexInputStateCreateInfo vi;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportDepthClipControlCreateInfoEXT clip;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendAttachmentState cb[8];
    VkPipelineColorBlendStateCreateInfo cbs;
    VkDynamicState dyn[24];
    VkPipelineDynamicStateCreateInfo dy;
    VkPipelineRenderingCreateInfo ri;
} States;                           /* filled in place: the create infos point into it */

static long g_failed, g_failed_lib[CVK_LIB_COUNT], g_failed_link;

static VkBlendFactor blend_factor(uint8_t f) {
    static const uint8_t lo[12] = {0, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_SRC_COLOR,
                                   VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR, VK_BLEND_FACTOR_SRC_ALPHA,
                                   VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_DST_ALPHA,
                                   VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA, VK_BLEND_FACTOR_DST_COLOR,
                                   VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR, VK_BLEND_FACTOR_SRC_ALPHA_SATURATE};
    if (f >= 1 && f <= 11) return (VkBlendFactor)lo[f];
    if (f >= 0x10 && f <= 0x13) return (VkBlendFactor)(VK_BLEND_FACTOR_SRC1_COLOR + (f - 0x10));
    if (f >= 0x61 && f <= 0x64) return (VkBlendFactor)(VK_BLEND_FACTOR_CONSTANT_COLOR + (f - 0x61));
    return VK_BLEND_FACTOR_ZERO;
}

static VkBlendOp blend_op(uint8_t op) { return op >= 1 && op <= 5 ? (VkBlendOp)(op - 1) : VK_BLEND_OP_ADD; }

static const VkDynamicState g_dyn[] = {
    VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT, VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT, VK_DYNAMIC_STATE_LINE_WIDTH,
    VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_BLEND_CONSTANTS, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
    VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_CULL_MODE,
    VK_DYNAMIC_STATE_FRONT_FACE, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
    VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, VK_DYNAMIC_STATE_STENCIL_OP,
    VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE, VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE, VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE,
    VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_BOUNDS};

static void fill_shaders(States *o, const PipeKey *k) {
    o->st[0] = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                 .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = k->vs, .pName = "main"};
    o->st[1] = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                 .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = k->fs, .pName = "main"};
    o->vi = (VkPipelineVertexInputStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                                   .vertexBindingDescriptionCount = k->nbind,
                                                   .pVertexBindingDescriptions = k->bind,
                                                   .vertexAttributeDescriptionCount = k->nattr,
                                                   .pVertexAttributeDescriptions = k->attr};
    o->ia = (VkPipelineInputAssemblyStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                     .topology = (VkPrimitiveTopology)k->topology};
    o->clip = (VkPipelineViewportDepthClipControlCreateInfoEXT){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT, .negativeOneToOne = VK_TRUE};
    o->vp = (VkPipelineViewportStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                                .pNext = k->clip_neg ? &o->clip : NULL};
    o->rs = (VkPipelineRasterizationStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                     .depthClampEnable = k->depth_clamp,
                                                     .polygonMode = (VkPolygonMode)k->polygon, .lineWidth = 1.0f};
}

static void fill_output(States *o, const PipeKey *k) {
    o->ms = (VkPipelineMultisampleStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                                   .rasterizationSamples = (VkSampleCountFlagBits)(k->samples ? k->samples : 1),
                                                   .pSampleMask = &k->sample_mask, .alphaToCoverageEnable = k->a2c};
    o->ds = (VkPipelineDepthStencilStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    for (uint32_t i = 0; i < k->ncolor; i++) {
        const uint8_t *b = k->blend[i];
        o->cb[i] = (VkPipelineColorBlendAttachmentState){
            .blendEnable = (k->blend_on >> i) & 1, .srcColorBlendFactor = blend_factor(b[1]),
            .dstColorBlendFactor = blend_factor(b[2]), .colorBlendOp = blend_op(b[5]),
            .srcAlphaBlendFactor = blend_factor(b[3]), .dstAlphaBlendFactor = blend_factor(b[4]),
            .alphaBlendOp = blend_op(b[6]), .colorWriteMask = (k->chanmask >> (4 * i)) & 15};
    }
    o->cbs = (VkPipelineColorBlendStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                                   .logicOpEnable = k->logic_op != 3,
                                                   .logicOp = (VkLogicOp)(k->logic_op & 15),
                                                   .attachmentCount = k->ncolor, .pAttachments = o->cb};
    uint32_t ndyn = (uint32_t)(sizeof g_dyn / sizeof g_dyn[0]) - (g_cvk.has_depth_bounds ? 0u : 2u);
    memcpy(o->dyn, g_dyn, ndyn * sizeof g_dyn[0]);
    if (g_cvk.has_dyn_clamp) o->dyn[ndyn++] = VK_DYNAMIC_STATE_DEPTH_CLAMP_ENABLE_EXT;   /* set by the draw (cvk_draw.c) */
    o->dy = (VkPipelineDynamicStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                               .dynamicStateCount = ndyn, .pDynamicStates = o->dyn};
    o->ri = (VkPipelineRenderingCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                                            .colorAttachmentCount = k->ncolor, .pColorAttachmentFormats = k->color,
                                            .depthAttachmentFormat = k->depth, .stencilAttachmentFormat = k->stencil};
}

VkPipeline cvk_pipe_build(const PipeKey *k) {
    States o;
    fill_shaders(&o, k);
    fill_output(&o, k);
    VkGraphicsPipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &o.ri,
                                       .stageCount = k->fs ? 2u : 1u, .pStages = o.st, .pVertexInputState = &o.vi,
                                       .pInputAssemblyState = &o.ia, .pViewportState = &o.vp,
                                       .pRasterizationState = &o.rs, .pMultisampleState = &o.ms,
                                       .pDepthStencilState = &o.ds, .pColorBlendState = &o.cbs, .pDynamicState = &o.dy,
                                       .layout = k->lay->layout};
    VkPipeline p = VK_NULL_HANDLE;
    VkResult r = vkCreateGraphicsPipelines(g_cvk.dev, cvk_pipeq_cache(), 1, &ci, NULL, &p);
    if (r != VK_SUCCESS) {
        if (__atomic_fetch_add(&g_failed, 1, __ATOMIC_RELAXED) < 8) {
            LOG_W("CVK", "vkCreateGraphicsPipelines: %d (%u attributes, %u targets)", (int)r, k->nattr, k->ncolor);
        }
        return VK_NULL_HANDLE;
    }
    return p;
}

void cvk_pipe_lib_key(int part, const PipeKey *k, PipeKey *out) {
    memset(out, 0, sizeof *out);
    if (part == CVK_LIB_VI) {
        out->nattr = k->nattr;
        out->nbind = k->nbind;
        memcpy(out->attr, k->attr, sizeof out->attr);
        memcpy(out->bind, k->bind, sizeof out->bind);
        out->topology = k->topology;
    } else if (part == CVK_LIB_PR) {
        out->vsh = k->vsh;
        out->vs = k->vs;
        out->polygon = k->polygon;
        out->depth_clamp = k->depth_clamp;
        out->clip_neg = k->clip_neg;
    } else if (part == CVK_LIB_FS) {
        out->fsh = k->fsh;
        out->fs = k->fs;
    } else {
        out->samples = k->samples;
        out->a2c = k->a2c;
        out->sample_mask = k->sample_mask;
        out->logic_op = k->logic_op;
        out->ncolor = k->ncolor;
        memcpy(out->color, k->color, sizeof out->color);
        out->depth = k->depth;
        out->stencil = k->stencil;
        memcpy(out->blend, k->blend, sizeof out->blend);
        out->blend_on = k->blend_on;
        out->chanmask = k->chanmask;
    }
}

/* One part of a pipeline, kept for linking (and for the optimized link later). The fragment shader part has no
 * multisample state: with dynamic rendering it reads it only for sample shading, which the game's stages do not ask
 * for; the fragment output part has it. Every part names every dynamic state; each reads those of its own state. */
VkPipeline cvk_pipe_build_lib(int part, const PipeKey *lk, VkPipelineLayout layout) {
    static const VkGraphicsPipelineLibraryFlagsEXT flags[CVK_LIB_COUNT] = {
        VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT,
        VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT,
        VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT,
        VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT};
    States o;
    fill_shaders(&o, lk);
    fill_output(&o, lk);
    VkGraphicsPipelineLibraryCreateInfoEXT li = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
                                                 .pNext = &o.ri, .flags = flags[part]};
    VkGraphicsPipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &li,
                                       .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR |
                                                VK_PIPELINE_CREATE_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT,
                                       .pDynamicState = &o.dy, .layout = layout};
    if (part == CVK_LIB_VI) {
        ci.pVertexInputState = &o.vi;
        ci.pInputAssemblyState = &o.ia;
    } else if (part == CVK_LIB_PR) {
        ci.stageCount = 1;
        ci.pStages = &o.st[0];
        ci.pViewportState = &o.vp;
        ci.pRasterizationState = &o.rs;
    } else if (part == CVK_LIB_FS) {
        ci.stageCount = lk->fs ? 1u : 0u;
        ci.pStages = &o.st[1];
        ci.pDepthStencilState = &o.ds;
    } else {
        ci.pMultisampleState = &o.ms;
        ci.pColorBlendState = &o.cbs;
    }
    VkPipeline p = VK_NULL_HANDLE;
    VkResult r = vkCreateGraphicsPipelines(g_cvk.dev, cvk_pipeq_cache(), 1, &ci, NULL, &p);
    if (r != VK_SUCCESS) {
        if (__atomic_fetch_add(&g_failed_lib[part], 1, __ATOMIC_RELAXED) < 4) {
            LOG_W("CVK", "pipeline library part %d: vkCreateGraphicsPipelines %d", part, (int)r);
        }
        return VK_NULL_HANDLE;
    }
    return p;
}

/* optimize 0: the fast link (no compiling: the draw can wait for it); 1: compiled across the parts, as a whole one */
VkPipeline cvk_pipe_link(const VkPipeline lib[CVK_LIB_COUNT], VkPipelineLayout layout, int optimize) {
    VkPipelineLibraryCreateInfoKHR li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR,
                                         .libraryCount = CVK_LIB_COUNT, .pLibraries = lib};
    VkGraphicsPipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &li,
                                       .flags = optimize ? VK_PIPELINE_CREATE_LINK_TIME_OPTIMIZATION_BIT_EXT : 0,
                                       .layout = layout};
    VkPipeline p = VK_NULL_HANDLE;
    VkResult r = vkCreateGraphicsPipelines(g_cvk.dev, cvk_pipeq_cache(), 1, &ci, NULL, &p);
    if (r != VK_SUCCESS) {
        if (__atomic_fetch_add(&g_failed_link, 1, __ATOMIC_RELAXED) < 4) {
            LOG_W("CVK", "pipeline link (%s): vkCreateGraphicsPipelines %d", optimize ? "optimized" : "fast", (int)r);
        }
        return VK_NULL_HANDLE;
    }
    return p;
}

void cvk_pipebuild_report(FILE *out) {
    fprintf(out, "cvk: pipeline builds failed: whole %ld; library parts %ld %ld %ld %ld; links %ld\n", g_failed,
            g_failed_lib[0], g_failed_lib[1], g_failed_lib[2], g_failed_lib[3], g_failed_link);
}
