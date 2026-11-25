/*
 * CerezaPC cvk — frame generation compute shaders (embedded GLSL -> SPIR-V via glslang -> VkPipeline) and matrix math.
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 */
#include <math.h>
#include "cvk_fg.h"

int wt_glsl_to_spirv(int stage, const char *src, uint32_t **words, size_t *count, char *log, size_t log_size);
void wt_spirv_free(uint32_t *words);

static const char k_fg_mv[] = {
#embed "fg/fg_mv.comp"
    , 0};
static const char k_fg_coarse[] = {
#embed "fg/fg_flow_coarse.comp"
    , 0};
static const char k_fg_fine[] = {
#embed "fg/fg_flow_fine.comp"
    , 0};
static const char k_fg_interp[] = {
#embed "fg/fg_interp.comp"
    , 0};

static const struct {
    const char *src, *name;
    int nbind;
} k_fg_prog[CVK_FG_COUNT] = {
    [CVK_FG_MV]     = {k_fg_mv, "fg_mv", 3},
    [CVK_FG_COARSE] = {k_fg_coarse, "fg_flow_coarse", 4},
    [CVK_FG_FINE]   = {k_fg_fine, "fg_flow_fine", 5},
    [CVK_FG_INTERP] = {k_fg_interp, "fg_interp", 4},
};

static VkPipeline g_pipe[CVK_FG_COUNT];

int cvk_fg_nbind(int prog) {
    return prog >= 0 && prog < CVK_FG_COUNT ? k_fg_prog[prog].nbind : 0;
}

VkPipeline cvk_fg_pipeline(int prog, VkPipelineLayout layout) {
    if (prog < 0 || prog >= CVK_FG_COUNT) return VK_NULL_HANDLE;
    if (g_pipe[prog]) return g_pipe[prog];

    char log[2048];
    uint32_t *words = NULL;
    size_t count = 0;
    if (!wt_glsl_to_spirv(5, k_fg_prog[prog].src, &words, &count, log, sizeof log)) {
        LOG_E("CVK", "framegen shader %s not compiled: %.300s", k_fg_prog[prog].name, log);
        return VK_NULL_HANDLE;
    }

    VkShaderModuleCreateInfo smci = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = count * 4,
        .pCode = words,
    };
    VkShaderModule mod = VK_NULL_HANDLE;
    VkResult r = vkCreateShaderModule(g_cvk.dev, &smci, NULL, &mod);
    wt_spirv_free(words);
    if (r != VK_SUCCESS || !mod) return VK_NULL_HANDLE;

    VkComputePipelineCreateInfo cpci = {
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_COMPUTE_BIT,
            .module = mod,
            .pName = "main",
        },
        .layout = layout,
    };
    VkPipeline p = VK_NULL_HANDLE;
    if (vkCreateComputePipelines(g_cvk.dev, VK_NULL_HANDLE, 1, &cpci, NULL, &p) != VK_SUCCESS) {
        LOG_E("CVK", "framegen compute pipeline %s failed", k_fg_prog[prog].name);
        p = VK_NULL_HANDLE;
    }
    vkDestroyShaderModule(g_cvk.dev, mod, NULL);
    g_pipe[prog] = p;
    return p;
}

int cvk_fg_invert4x4(const float m[16], float out[16]) {
    double inv[16];
    inv[0]  =  m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4]  = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8]  =  m[4]*m[9]*m[15]  - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14]  + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
    inv[1]  = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5]  =  m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9]  = -m[0]*m[9]*m[15]  + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] =  m[0]*m[9]*m[14]  - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
    inv[2]  =  m[1]*m[6]*m[15]  - m[1]*m[7]*m[14]  - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7]  - m[13]*m[3]*m[6];
    inv[6]  = -m[0]*m[6]*m[15]  + m[0]*m[7]*m[14]  + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7]  + m[12]*m[3]*m[6];
    inv[10] =  m[0]*m[5]*m[15]  - m[0]*m[7]*m[13]  - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7]  - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14]  + m[0]*m[6]*m[13]  + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6]  + m[12]*m[2]*m[5];
    inv[3]  = -m[1]*m[6]*m[11]  + m[1]*m[7]*m[10]  + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7]   + m[9]*m[3]*m[6];
    inv[7]  =  m[0]*m[6]*m[11]  - m[0]*m[7]*m[10]  - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7]   - m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11]  + m[0]*m[7]*m[9]   + m[4]*m[1]*m[11] - m[4]*m[3]*m[9]  - m[8]*m[1]*m[7]   + m[8]*m[3]*m[5];
    inv[15] =  m[0]*m[5]*m[10]  - m[0]*m[6]*m[9]   - m[4]*m[1]*m[10] + m[4]*m[2]*m[9]  + m[8]*m[1]*m[6]   - m[8]*m[2]*m[5];
    double det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12];
    if (fabs(det) < 1e-12) return 0;
    double id = 1.0 / det;
    for (int i = 0; i < 16; i++) out[i] = (float)(inv[i] * id);
    return 1;
}

void cvk_fg_transpose4x4(const float src[16], float dst[16]) {
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) dst[c * 4 + r] = src[r * 4 + c];
    }
}
