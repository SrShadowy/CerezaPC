/*
 * CerezaPC cvk — ASTC decoded on the GPU (comp/astc.comp, a port of the CPU decoder in tex_astc.c).
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * The CPU only deswizzles a level's blocks into the staging ring (16 bytes per block, 4 to 9 times less than the RGBA
 * texels); one dispatch decodes them into staging space next to it, which the upload then copies into the image as
 * before (cvk_up.c). One invocation per block. Each dispatch takes a descriptor set from a pool that cvk_up_reset
 * empties after the submit's wait, with the ring. CVK_ASTC_CPU=1 keeps the CPU decoder (the threads of cvk_up.c);
 * CVK_DUMP_TEX compares the GPU's texels with the CPU decoder, texture by texture.
 */
#include <stdlib.h>
#include <string.h>

#include "cvk_internal.h"
#include "tex_decode.h"

int wt_glsl_to_spirv(int stage, const char *src, uint32_t **words, size_t *count, char *log, size_t log_size);
void wt_spirv_free(uint32_t *words);

static const char k_main[] = {
#embed "comp/astc.comp"
    , 0};
static const char k_endpoints[] = {
#embed "comp/astc_endpoints.glsl"
    , 0};
static const char k_block[] = {
#embed "comp/astc_block.glsl"
    , 0};

#define CVK_ASTC_SETS 4096           /* dispatches per submit; past that the CPU decodes (counted) */

typedef struct { uint32_t in_off, out_off, w, h, bw, bh, srgb, wb, hb; } AstcPC;

static struct {
    int state;                       /* 0 not tried yet, 1 ready, -1 off (CVK_ASTC_CPU=1 or a failure) */
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl;
    VkPipeline pipe;
    VkDescriptorPool pool[CVK_EXEC_SLOTS];
    int used[CVK_EXEC_SLOTS];
    int slot;
    long levels, blocks, no_set;
} g;

/* astc.comp with its two #include lines replaced by the embedded files */
static char *source(void) {
    static const struct { const char *line, *text; } inc[2] = {
        {"#include \"astc_endpoints.glsl\"", k_endpoints}, {"#include \"astc_block.glsl\"", k_block}};
    size_t cap = strlen(k_main) + strlen(k_endpoints) + strlen(k_block) + 1;
    char *out = malloc(cap), *w = out;
    if (!out) return NULL;
    for (const char *s = k_main; *s;) {
        const char *end = strchr(s, '\n');
        size_t n = end ? (size_t)(end - s) + 1 : strlen(s);
        const char *text = NULL;
        for (int i = 0; i < 2; i++) {
            if (!strncmp(s, inc[i].line, strlen(inc[i].line))) text = inc[i].text;
        }
        size_t m = text ? strlen(text) : n;
        memcpy(w, text ? text : s, m);
        w += m;
        s += n;
    }
    *w = 0;
    return out;
}

static VkShaderModule module(void) {
    char *src = source(), log[2048];
    uint32_t *words = NULL;
    size_t count = 0;
    VkShaderModule m = VK_NULL_HANDLE;
    if (src && wt_glsl_to_spirv(5, src, &words, &count, log, sizeof log)) {
        VkShaderModuleCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = count * 4,
                                       .pCode = words};
        vkCreateShaderModule(g_cvk.dev, &ci, NULL, &m);
        wt_spirv_free(words);
    } else {
        LOG_E("CVK", "ASTC decode shader not compiled: %.400s", src ? log : "no memory");
    }
    free(src);
    return m;
}

static int setup(void) {
    const char *e = getenv("CVK_ASTC_CPU");
    if (e && e[0] == '1') {
        LOG_I("CVK", "ASTC: decoded on the CPU (CVK_ASTC_CPU=1)");
        return 0;
    }
    VkDescriptorSetLayoutBinding b[2] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL}};
    VkDescriptorSetLayoutCreateInfo dl = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2,
                                          .pBindings = b};
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(AstcPC)};
    VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * CVK_ASTC_SETS};
    VkDescriptorPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = CVK_ASTC_SETS,
                                     .poolSizeCount = 1, .pPoolSizes = &ps};
    if (vkCreateDescriptorSetLayout(g_cvk.dev, &dl, NULL, &g.dsl) != VK_SUCCESS) return 0;
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
                                     .pSetLayouts = &g.dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
    if (vkCreatePipelineLayout(g_cvk.dev, &li, NULL, &g.pl) != VK_SUCCESS) return 0;
    for (int i = 0; i < CVK_EXEC_SLOTS; i++) {
        if (vkCreateDescriptorPool(g_cvk.dev, &pi, NULL, &g.pool[i]) != VK_SUCCESS) return 0;
    }
    VkShaderModule m = module();
    if (!m) return 0;
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"},
                                      .layout = g.pl};
    VkResult r = vkCreateComputePipelines(g_cvk.dev, VK_NULL_HANDLE, 1, &ci, NULL, &g.pipe);
    vkDestroyShaderModule(g_cvk.dev, m, NULL);
    if (r != VK_SUCCESS) {
        LOG_E("CVK", "ASTC decode pipeline: %d", (int)r);
        return 0;
    }
    LOG_I("CVK", "ASTC: decoded on the GPU");
    return 1;
}

int cvk_astc_ready(void) {
    if (!g.state) g.state = setup() ? 1 : -1;
    return g.state > 0;
}

/* Records the decode of w x h texels: blocks at in + in_off, RGBA8 rows of w texels to out + out_off (both multiples
 * of 4). 0 = not recorded (no GPU decoder or no descriptor set left): the caller decodes on the CPU. */
int cvk_astc_decode(VkCommandBuffer cmd, int fmt, VkBuffer in, VkDeviceSize in_off, VkBuffer out, VkDeviceSize out_off,
                    int w, int h) {
    const TexFormat *f = tex_format(fmt);
    if (!f || !cvk_astc_ready()) return 0;
    if (g.used[g.slot] == CVK_ASTC_SETS) {
        g.no_set++;
        return 0;
    }
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                      .descriptorPool = g.pool[g.slot], .descriptorSetCount = 1, .pSetLayouts = &g.dsl};
    VkDescriptorSet set;
    if (vkAllocateDescriptorSets(g_cvk.dev, &ai, &set) != VK_SUCCESS) {
        g.no_set++;
        return 0;
    }
    g.used[g.slot]++;
    VkDescriptorBufferInfo bi[2] = {{in, 0, VK_WHOLE_SIZE}, {out, 0, VK_WHOLE_SIZE}};
    VkWriteDescriptorSet wr[2] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi[0]},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi[1]}};
    vkUpdateDescriptorSets(g_cvk.dev, 2, wr, 0, NULL);
    AstcPC pc = {(uint32_t)(in_off / 4), (uint32_t)(out_off / 4), (uint32_t)w, (uint32_t)h, f->bw, f->bh, f->srgb ? 1u : 0u,
                 (uint32_t)((w + f->bw - 1) / f->bw), (uint32_t)((h + f->bh - 1) / f->bh)};
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.pl, 0, 1, &set, 0, NULL);
    vkCmdPushConstants(cmd, g.pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, &pc);
    vkCmdDispatch(cmd, (pc.wb + 7) / 8, (pc.hb + 7) / 8, 1);
    g.levels++;
    g.blocks += (long)pc.wb * pc.hb;
    return 1;
}

/* what the dispatches wrote, readable by the copies into the images that follow */
void cvk_astc_barrier(VkCommandBuffer cmd) {
    VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0,
                         NULL);
}

/* after the submit's wait (cvk_up_reset_slot): the sets of that slot's dispatches are free again */
void cvk_astc_slot(int slot) {
    g.slot = slot >= 0 && slot < CVK_EXEC_SLOTS ? slot : 0;
}

void cvk_astc_reset_slot(int slot) {
    if (slot < 0 || slot >= CVK_EXEC_SLOTS) return;
    if (g.pool[slot] && g.used[slot]) vkResetDescriptorPool(g_cvk.dev, g.pool[slot], 0);
    g.used[slot] = 0;
}

void cvk_astc_reset(void) {
    cvk_astc_reset_slot(g.slot);
}

void cvk_astc_report(FILE *out) {
    fprintf(out, "cvk: ASTC on the GPU: %s, %ld levels (%ld blocks), %ld decoded on the CPU for want of a descriptor set\n",
            g.state > 0 ? "on" : "off", g.levels, g.blocks, g.no_set);
}
