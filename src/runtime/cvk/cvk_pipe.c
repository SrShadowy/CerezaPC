/*
 * CerezaPC cvk — graphics pipelines: descriptor layouts per stage pair, vertex input, the pipeline cache.
 * Linux First: POSIX / C11. Budget: <= 450 lines (engine).
 *
 * The pipeline holds what Vulkan 1.3 cannot set per draw: the two modules, vertex input, topology, polygon mode, depth
 * clamp, target formats and samples, blend, write masks, logic op, alpha to coverage, NVN's depth range (-1..1 through
 * VK_EXT_depth_clip_control). Everything else is dynamic state (cvk_draw.c). Orientation (lesson 4 of cvk.h): the
 * viewport is flipped by the draw and NVN's front face is used as it is.
 */
#include <stdlib.h>
#include <string.h>

#include "cvk_draw.h"

#define CVK_PIPE_BUCKETS 4096
#define CVK_ZERO_BINDING 16         /* the vertex binding of the zero buffer: attributes the game left unbound */

typedef struct {
    const CvkLayout *lay;
    VkShaderModule vs, fs;
    uint32_t nattr, nbind;
    VkVertexInputAttributeDescription attr[16];
    VkVertexInputBindingDescription bind[17];
    uint32_t topology, polygon, depth_clamp, clip_neg, samples, a2c, logic_op, ncolor;
    VkFormat color[8], depth, stencil;
    uint8_t blend[8][8];
    uint32_t blend_on, chanmask, sample_mask;
} PipeKey;

typedef struct PipeEntry { PipeKey key; CvkPipe p; struct PipeEntry *next; } PipeEntry;

static PipeEntry *g_pipes[CVK_PIPE_BUCKETS];
static CvkLayout *g_layouts[CVK_PIPE_BUCKETS];
static VkPipelineCache g_cache;
static long g_npipes, g_nlayouts, g_failed, g_failed_layout, g_divisor;

static uint64_t fnv(const void *p, size_t n) {
    const uint8_t *b = p;
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

/* ---- descriptor layouts (bindings of cvk_sh.h) */
static void add(CvkLayout *l, int set, uint16_t binding, int stage, int kind, int index, int smp) {
    if (l->nb[set] >= 64) return;
    CvkBinding *b = &l->b[set][l->nb[set]++];
    b->binding = binding;
    b->stage = (uint8_t)stage;
    b->kind = (uint8_t)kind;
    b->index = (uint8_t)index;
    b->smp = (uint8_t)smp;
}

static VkShaderStageFlags stage_flag(int s) {
    return s == 0 ? VK_SHADER_STAGE_VERTEX_BIT : s == 5 ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
}

static void layout_bindings(CvkLayout *l, const CvkShader *sh) {
    const MxOut *m = &sh->meta;
    int s = sh->stage;
    unsigned base = CVK_SH_STRIDE * (unsigned)s;
    for (int n = 0; n < 18; n++) {                       /* c0: compute only (graphics stages never read it) */
        if (m->cbufs >> n & 1) add(l, 0, (uint16_t)(base + (unsigned)n), s, CVK_B_CBUF, n, 0);
    }
    for (int k = 0; k < 16; k++) {
        if (m->ssbos >> k & 1) add(l, 0, (uint16_t)(base + CVK_SH_SSBO + (unsigned)k), s, CVK_B_SSBO, k, 0);
    }
    for (int k = 0; k < m->nsmp; k++) add(l, 1, m->smp[k].binding, s, CVK_B_TEX, m->smp[k].unit, k);
    for (int k = 0; k < 8; k++) {
        if (m->images >> k & 1) add(l, 1, (uint16_t)(base + CVK_SH_IMAGE + (unsigned)k), s, CVK_B_IMAGE, k, 0);
    }
}

static VkDescriptorSetLayout set_layout(const CvkLayout *l, int set) {
    VkDescriptorSetLayoutBinding b[64];
    for (int i = 0; i < l->nb[set]; i++) {
        const CvkBinding *x = &l->b[set][i];
        static const VkDescriptorType type[4] = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                 VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
        b[i] = (VkDescriptorSetLayoutBinding){.binding = x->binding, .descriptorType = type[x->kind], .descriptorCount = 1,
                                              .stageFlags = stage_flag(x->stage)};
    }
    VkDescriptorSetLayoutCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                          .bindingCount = (uint32_t)l->nb[set], .pBindings = b};
    VkDescriptorSetLayout out = VK_NULL_HANDLE;
    vkCreateDescriptorSetLayout(g_cvk.dev, &ci, NULL, &out);
    return out;
}

/* one layout per (vertex, fragment) module pair, or per compute module (fs NULL); push constants: the MXPC block */
const CvkLayout *cvk_layout_get(const CvkShader *vs, const CvkShader *fs) {
    uint64_t h = (uint64_t)(uintptr_t)vs * 31u + (uint64_t)(uintptr_t)fs;
    CvkLayout **bucket = &g_layouts[(h >> 4) % CVK_PIPE_BUCKETS];
    for (CvkLayout *l = *bucket; l; l = l->next) {
        if (l->vs == vs && l->fs == fs) return l;
    }
    CvkLayout *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    l->vs = vs;
    l->fs = fs;
    layout_bindings(l, vs);
    if (fs) layout_bindings(l, fs);
    l->set[0] = set_layout(l, 0);
    l->set[1] = set_layout(l, 1);
    VkPushConstantRange pc = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 24};   /* MXPC with mx_fcs */
    VkPipelineLayoutCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 2,
                                     .pSetLayouts = l->set, .pushConstantRangeCount = vs->stage == 5 ? 0u : 1u,
                                     .pPushConstantRanges = &pc};
    if (!l->set[0] || !l->set[1] || vkCreatePipelineLayout(g_cvk.dev, &ci, NULL, &l->layout) != VK_SUCCESS) {
        if (g_failed_layout++ < 4) LOG_W("CVK", "pipeline layout of a stage pair failed (%d + %d bindings)", l->nb[0], l->nb[1]);
        free(l);
        return NULL;
    }
    l->next = *bucket;
    *bucket = l;
    g_nlayouts++;
    return l;
}

/* ---- vertex input: the attributes the vertex stage reads, from the bound attribute and stream state */
int cvk_vertex_input(const CvkShader *vs, const CvkDrawState *s, VkVertexInputAttributeDescription *attr, uint32_t *nattr,
                     VkVertexInputBindingDescription *bind, uint32_t *nbind, uint32_t *int_attrs, uint32_t *sint_attrs) {
    uint32_t used_streams = 0, zero = 0;
    *nattr = *nbind = *int_attrs = *sint_attrs = 0;
    for (uint32_t n = 0; n < 16; n++) {
        if (!(vs->meta.in_attr >> n & 1)) continue;
        uint32_t v = s->vattr[n], stream = (v >> 8) & 31;
        int kind = 0;
        VkFormat f = (v & 0xff) ? cvk_vertex_format((int)(v & 0xff), &kind) : VK_FORMAT_UNDEFINED;
        if (f == VK_FORMAT_UNDEFINED || stream >= 16) {        /* unbound: zeros from the zero buffer */
            attr[(*nattr)++] = (VkVertexInputAttributeDescription){n, CVK_ZERO_BINDING, VK_FORMAT_R32G32B32A32_SFLOAT, 0};
            zero = 1;
            continue;
        }
        attr[(*nattr)++] = (VkVertexInputAttributeDescription){n, stream, f, v >> 14};
        used_streams |= 1u << stream;
        if (kind) *int_attrs |= 1u << n;
        if (kind == 2) *sint_attrs |= 1u << n;
    }
    for (uint32_t st = 0; st < 16; st++) {
        if (!(used_streams >> st & 1)) continue;
        uint32_t div = s->vstream[st][1];
        if (div > 1) g_divisor++;                  /* shortcut: a divisor above 1 is read as 1 (none seen) */
        bind[(*nbind)++] = (VkVertexInputBindingDescription){st, s->vstream[st][0],
                                                             div ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX};
    }
    if (zero) bind[(*nbind)++] = (VkVertexInputBindingDescription){CVK_ZERO_BINDING, 0, VK_VERTEX_INPUT_RATE_VERTEX};
    return (int)used_streams;
}

/* ---- the fixed-function translation */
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

static VkPrimitiveTopology topology(uint32_t mode) {
    static const VkPrimitiveTopology t[15] = {
        VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_LINE_STRIP, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN, VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_LINE_STRIP_WITH_ADJACENCY, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP_WITH_ADJACENCY, VK_PRIMITIVE_TOPOLOGY_PATCH_LIST};
    return mode < 15 ? t[mode] : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;   /* line loop, quads: indices made by cvk_draw.c */
}

static void make_key(PipeKey *k, const CvkPipeIn *in, const CvkDrawState *s, const CvkLayout *lay) {
    memset(k, 0, sizeof *k);
    k->lay = lay;
    k->vs = in->vs->module;
    k->fs = in->fs ? in->fs->module : VK_NULL_HANDLE;
    uint32_t ia, sa;
    cvk_vertex_input(in->vs, s, k->attr, &k->nattr, k->bind, &k->nbind, &ia, &sa);
    k->topology = (uint32_t)topology(in->mode);
    k->polygon = s->poly[2] == 0 ? VK_POLYGON_MODE_POINT : s->poly[2] == 1 ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    k->depth_clamp = s->depth_clamp && g_cvk.has_depth_clamp;
    k->clip_neg = cvk_depth_mode() == 0 && g_cvk.has_clip_control;
    k->samples = (uint32_t)(in->samples > 0 ? in->samples : 1);
    k->a2c = s->ms[1] & 1;
    k->sample_mask = s->sample_mask;
    k->logic_op = s->color[1] != 3 && g_cvk.has_logic_op ? s->color[1] : 3;
    k->ncolor = (uint32_t)in->ncolor;
    memcpy(k->color, in->color, sizeof k->color);
    k->depth = in->depth;
    for (uint32_t i = 0; i < k->ncolor; i++) {
        memcpy(k->blend[i], s->blend[i], 8);
        k->blend[i][7] = 0;
    }
    k->blend_on = s->color[0] & ((1u << k->ncolor) - 1u);
    k->chanmask = k->ncolor >= 8 ? s->chanmask : s->chanmask & ((1u << (4 * k->ncolor)) - 1u);
}

static VkPipeline build(const PipeKey *k) {
    VkPipelineShaderStageCreateInfo st[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = k->vs, .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = k->fs, .pName = "main"},
    };
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                               .vertexBindingDescriptionCount = k->nbind, .pVertexBindingDescriptions = k->bind,
                                               .vertexAttributeDescriptionCount = k->nattr, .pVertexAttributeDescriptions = k->attr};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                 .topology = (VkPrimitiveTopology)k->topology};
    VkPipelineViewportDepthClipControlCreateInfoEXT clip = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT,
                                                            .negativeOneToOne = VK_TRUE};
    VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                            .pNext = k->clip_neg ? &clip : NULL};
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                 .depthClampEnable = k->depth_clamp, .polygonMode = (VkPolygonMode)k->polygon,
                                                 .lineWidth = 1.0f};
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                               .rasterizationSamples = (VkSampleCountFlagBits)k->samples,
                                               .pSampleMask = &k->sample_mask, .alphaToCoverageEnable = k->a2c};
    VkPipelineDepthStencilStateCreateInfo ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState cb[8];
    for (uint32_t i = 0; i < k->ncolor; i++) {
        const uint8_t *b = k->blend[i];
        cb[i] = (VkPipelineColorBlendAttachmentState){
            .blendEnable = (k->blend_on >> i) & 1, .srcColorBlendFactor = blend_factor(b[1]),
            .dstColorBlendFactor = blend_factor(b[2]), .colorBlendOp = blend_op(b[5]),
            .srcAlphaBlendFactor = blend_factor(b[3]), .dstAlphaBlendFactor = blend_factor(b[4]),
            .alphaBlendOp = blend_op(b[6]), .colorWriteMask = (k->chanmask >> (4 * i)) & 15};
    }
    VkPipelineColorBlendStateCreateInfo cbs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                               .logicOpEnable = k->logic_op != 3, .logicOp = (VkLogicOp)(k->logic_op & 15),
                                               .attachmentCount = k->ncolor, .pAttachments = cb};
    static const VkDynamicState dyn[] = {
        VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT, VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT, VK_DYNAMIC_STATE_LINE_WIDTH,
        VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_BLEND_CONSTANTS, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
        VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_CULL_MODE,
        VK_DYNAMIC_STATE_FRONT_FACE, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
        VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, VK_DYNAMIC_STATE_STENCIL_OP,
        VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE, VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE, VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE,
        VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_BOUNDS};
    VkPipelineDynamicStateCreateInfo dy = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                           .dynamicStateCount = (uint32_t)(sizeof dyn / sizeof dyn[0]) - (g_cvk.has_depth_bounds ? 0u : 2u),
                                           .pDynamicStates = dyn};
    VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                                        .colorAttachmentCount = k->ncolor, .pColorAttachmentFormats = k->color,
                                        .depthAttachmentFormat = k->depth, .stencilAttachmentFormat = k->stencil};
    VkGraphicsPipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri,
                                       .stageCount = k->fs ? 2u : 1u, .pStages = st, .pVertexInputState = &vi,
                                       .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs,
                                       .pMultisampleState = &ms, .pDepthStencilState = &ds, .pColorBlendState = &cbs,
                                       .pDynamicState = &dy, .layout = k->lay->layout};
    if (!g_cache) {
        VkPipelineCacheCreateInfo pc = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        vkCreatePipelineCache(g_cvk.dev, &pc, NULL, &g_cache);
    }
    VkPipeline p = VK_NULL_HANDLE;
    VkResult r = vkCreateGraphicsPipelines(g_cvk.dev, g_cache, 1, &ci, NULL, &p);
    if (r != VK_SUCCESS) {
        if (g_failed++ < 8) LOG_W("CVK", "vkCreateGraphicsPipelines: %d (%u attributes, %u targets)", (int)r, k->nattr, k->ncolor);
        return VK_NULL_HANDLE;
    }
    return p;
}

/* shortcut: one lock-free table; pipelines are made on the submitting thread under g_cvk.lock */
const CvkPipe *cvk_pipe_get(const CvkPipeIn *in, const CvkDrawState *s) {
    if (!in->vs || in->vs->state != CVK_SH_READY || (in->fs && in->fs->state != CVK_SH_READY)) return NULL;
    const CvkLayout *lay = cvk_layout_get(in->vs, in->fs);
    if (!lay) return NULL;
    PipeKey k;
    make_key(&k, in, s, lay);
    if (in->depth != VK_FORMAT_UNDEFINED && (cvk_aspect(in->depth) & VK_IMAGE_ASPECT_STENCIL_BIT)) k.stencil = in->depth;
    if (in->depth != VK_FORMAT_UNDEFINED && !(cvk_aspect(in->depth) & VK_IMAGE_ASPECT_DEPTH_BIT)) k.depth = VK_FORMAT_UNDEFINED;
    PipeEntry **bucket = &g_pipes[fnv(&k, sizeof k) % CVK_PIPE_BUCKETS];
    for (PipeEntry *e = *bucket; e; e = e->next) {
        if (memcmp(&e->key, &k, sizeof k) == 0) return e->p.pipe ? &e->p : NULL;
    }
    PipeEntry *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->key = k;
    e->p.lay = lay;
    e->p.pipe = build(&k);                       /* a failed key stays in the table: it is not tried again */
    e->next = *bucket;
    *bucket = e;
    g_npipes++;
    return e->p.pipe ? &e->p : NULL;
}

/* compute: one pipeline per module, kept in the module's layout entry */
typedef struct CompEntry { const CvkShader *cs; CvkPipe p; struct CompEntry *next; } CompEntry;
static CompEntry *g_comp[256];
static long g_ncomp, g_failed_comp;

const CvkPipe *cvk_pipe_compute(const CvkShader *cs) {
    if (!cs || cs->state != CVK_SH_READY) return NULL;
    CompEntry **bucket = &g_comp[((uintptr_t)cs >> 4) % 256];
    for (CompEntry *e = *bucket; e; e = e->next) {
        if (e->cs == cs) return e->p.pipe ? &e->p : NULL;
    }
    CompEntry *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->cs = cs;
    e->p.lay = cvk_layout_get(cs, NULL);
    if (e->p.lay) {
        VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                          .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                    .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = cs->module, .pName = "main"},
                                          .layout = e->p.lay->layout};
        if (vkCreateComputePipelines(g_cvk.dev, g_cache, 1, &ci, NULL, &e->p.pipe) != VK_SUCCESS) {
            e->p.pipe = VK_NULL_HANDLE;
            if (g_failed_comp++ < 4) LOG_W("CVK", "vkCreateComputePipelines failed");
        }
    }
    e->next = *bucket;
    *bucket = e;
    g_ncomp++;
    return e->p.pipe ? &e->p : NULL;
}

void cvk_pipe_report(FILE *out) {
    fprintf(out, "cvk: compute pipelines %ld (%ld failed)\n", g_ncomp, g_failed_comp);
    fprintf(out, "cvk: pipelines %ld (%ld failed), layouts %ld (%ld failed), instance divisors above 1: %ld\n", g_npipes,
            g_failed, g_nlayouts, g_failed_layout, g_divisor);
}
