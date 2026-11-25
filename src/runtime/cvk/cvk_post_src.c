/*
 * CerezaPC cvk — post-processing shaders: GLSL sources embedded in the executable (the files of src/runtime/cvk/post, the SMAA
 * library and AMD's FSR 1 headers from third_party/), compiled once by the glslang inside the executable, and the
 * graphics pipelines that draw them (one full-screen triangle, no vertex input, no depth, dynamic viewport).
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 */
#include <stdlib.h>
#include <string.h>

#include "cvk_post.h"

int wt_glsl_to_spirv(int stage, const char *src, uint32_t **words, size_t *count, char *log, size_t log_size);
void wt_spirv_free(uint32_t *words);

static const char k_fullscreen_vert[] = {
#embed "post/fullscreen.vert"
    , 0};
static const char k_scale_frag[] = {
#embed "post/scale.frag"
    , 0};
static const char k_fxaa_frag[] = {
#embed "post/fxaa.frag"
    , 0};
static const char k_smaa_edge_vert[] = {
#embed "post/smaa_edge.vert"
    , 0};
static const char k_smaa_edge_frag[] = {
#embed "post/smaa_edge.frag"
    , 0};
static const char k_smaa_weight_vert[] = {
#embed "post/smaa_weight.vert"
    , 0};
static const char k_smaa_weight_frag[] = {
#embed "post/smaa_weight.frag"
    , 0};
static const char k_smaa_blend_vert[] = {
#embed "post/smaa_blend.vert"
    , 0};
static const char k_smaa_blend_frag[] = {
#embed "post/smaa_blend.frag"
    , 0};
static const char k_fsr_easu_frag[] = {
#embed "post/fsr_easu.frag"
    , 0};
static const char k_fsr_rcas_frag[] = {
#embed "post/fsr_rcas.frag"
    , 0};
static const char k_smaa_lib[] = {
#embed "../third_party/smaa/SMAA.glsl"
    , 0};
static const char k_ffx_a[] = {
#embed "../third_party/ffx_fsr1/ffx_a.h"
    , 0};
static const char k_ffx_fsr1[] = {
#embed "../third_party/ffx_fsr1/ffx_fsr1.h"
    , 0};

const uint8_t cvk_smaa_area[] = {
#embed "../third_party/smaa/smaa_area_160x560_rg8.bin"
};
const uint8_t cvk_smaa_search[] = {
#embed "../third_party/smaa/smaa_search_64x16_r8.bin"
};

/* each program: vertex source, fragment source, sampled images */
static const struct { const char *vs, *fs, *name; int nsrc; } k_prog[CVK_P_COUNT] = {
    [CVK_P_SCALE] = {k_fullscreen_vert, k_scale_frag, "scale", 1},
    [CVK_P_FXAA] = {k_fullscreen_vert, k_fxaa_frag, "fxaa", 1},
    [CVK_P_SMAA_EDGE] = {k_smaa_edge_vert, k_smaa_edge_frag, "smaa edges", 1},
    [CVK_P_SMAA_WEIGHT] = {k_smaa_weight_vert, k_smaa_weight_frag, "smaa weights", 3},
    [CVK_P_SMAA_BLEND] = {k_smaa_blend_vert, k_smaa_blend_frag, "smaa blend", 2},
    [CVK_P_EASU] = {k_fullscreen_vert, k_fsr_easu_frag, "fsr easu", 1},
    [CVK_P_RCAS] = {k_fullscreen_vert, k_fsr_rcas_frag, "fsr rcas", 1},
};

int cvk_post_nsrc(int prog) { return k_prog[prog].nsrc; }

/* the source with each #include "name" line replaced by the embedded file of that name */
static char *expand(const char *src) {
    static const struct { const char *name, *text; } inc[] = {
        {"SMAA.glsl", k_smaa_lib}, {"ffx_a.h", k_ffx_a}, {"ffx_fsr1.h", k_ffx_fsr1}};
    size_t cap = strlen(src) + 1;
    for (size_t i = 0; i < sizeof inc / sizeof inc[0]; i++) cap += strlen(inc[i].text) + 1;
    char *out = malloc(cap), *w = out;
    if (!out) return NULL;
    for (const char *line = src; *line;) {
        const char *end = strchr(line, '\n');
        size_t n = end ? (size_t)(end - line) + 1 : strlen(line);
        const char *text = NULL;
        for (size_t i = 0; i < sizeof inc / sizeof inc[0] && !strncmp(line, "#include \"", 10); i++) {
            if (!strncmp(line + 10, inc[i].name, strlen(inc[i].name))) text = inc[i].text;
        }
        size_t m = text ? strlen(text) : n;
        memcpy(w, text ? text : line, m);
        w += m;
        if (text) *w++ = '\n';
        line += n;
    }
    *w = 0;
    return out;
}

static VkShaderModule compile(const char *src, int stage, const char *name) {
    char *full = expand(src), log[2048];
    uint32_t *words = NULL;
    size_t count = 0;
    VkShaderModule m = VK_NULL_HANDLE;
    if (full && wt_glsl_to_spirv(stage, full, &words, &count, log, sizeof log)) {
        VkShaderModuleCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = count * 4,
                                       .pCode = words};
        vkCreateShaderModule(g_cvk.dev, &ci, NULL, &m);
        wt_spirv_free(words);
    } else {
        LOG_E("CVK", "post-processing shader %s (stage %d) not compiled: %.300s", name, stage, full ? log : "no memory");
    }
    free(full);
    return m;
}

/* ---- pipelines: one per (program, target format) */
#define CVK_POST_PIPES 32
static struct { int prog; VkFormat fmt; VkPipeline pipe; } g_pipe[CVK_POST_PIPES];
static int g_npipe;
static VkShaderModule g_vs[CVK_P_COUNT], g_fs[CVK_P_COUNT];

VkPipeline cvk_post_pipeline(int prog, VkFormat fmt, VkPipelineLayout layout) {
    for (int i = 0; i < g_npipe; i++) {
        if (g_pipe[i].prog == prog && g_pipe[i].fmt == fmt) return g_pipe[i].pipe;
    }
    if (!g_vs[prog]) g_vs[prog] = compile(k_prog[prog].vs, 0, k_prog[prog].name);
    if (!g_fs[prog]) g_fs[prog] = compile(k_prog[prog].fs, 1, k_prog[prog].name);
    if (!g_vs[prog] || !g_fs[prog] || g_npipe == CVK_POST_PIPES) return VK_NULL_HANDLE;
    VkPipelineShaderStageCreateInfo st[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = g_vs[prog], .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = g_fs[prog], .pName = "main"}};
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                 .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1,
                                            .scissorCount = 1};
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                 .polygonMode = VK_POLYGON_MODE_FILL, .lineWidth = 1.0f};
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                               .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    VkPipelineColorBlendAttachmentState cba = {.colorWriteMask = 15};
    VkPipelineColorBlendStateCreateInfo cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                              .attachmentCount = 1, .pAttachments = &cba};
    static const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2,
                                           .pDynamicStates = dyn};
    VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1,
                                        .pColorAttachmentFormats = &fmt};
    VkGraphicsPipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri, .stageCount = 2,
                                       .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia,
                                       .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms,
                                       .pColorBlendState = &cb, .pDynamicState = &dy, .layout = layout};
    VkPipeline p = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(g_cvk.dev, VK_NULL_HANDLE, 1, &ci, NULL, &p) != VK_SUCCESS) {
        LOG_E("CVK", "post-processing pipeline %s failed", k_prog[prog].name);
        return VK_NULL_HANDLE;
    }
    g_pipe[g_npipe].prog = prog;
    g_pipe[g_npipe].fmt = fmt;
    g_pipe[g_npipe++].pipe = p;
    return p;
}
