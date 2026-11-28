/*
 * CerezaPC cvk — compute dispatches (nvnCommandBufferDispatchCompute).
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * Outside any pass. Resources as for draws (cvk_bind.c), with stage 5's bindings. Lesson 2 of cvk.h: what a dispatch
 * writes must reach every later reader. On the GPU a full barrier follows each dispatch (shortcut: the NVN barrier bits
 * are not narrowed yet); storage buffers it writes share their span with later readers of the same submit and are copied
 * back to guest memory after the submit's wait (cvk_buf.c), where the next submits and the CPU read them.
 */
#include <string.h>

#include "cvk_draw.h"

static long g_dispatches, g_skipped_prog, g_skipped_pipe, g_variants;

int cvk_dispatch(VkCommandBuffer cmd, CvkPass *pass, const CvkDrawState *s, const uint32_t groups[3]) {
    CvkProgram *p = s->prog[5];
    CvkShader *cs = p && cvk_shq_wait(p) ? p->sh[5] : NULL;
    if (!cs || cs->state != CVK_SH_READY) {
        g_skipped_prog++;
        return 0;
    }
    static CvkBound b;                                   /* large: kept out of the stack (one dispatch at a time, under the lock) */
    uint32_t int_tex, sint_tex;
    cvk_bind_resolve(s, 5, cs->meta.tex_units, cs->meta.images, &b, &int_tex, &sint_tex);
    if (int_tex & cs->meta.int_dep) {
        cs = cvk_shader_variant(p, 5, 0, 0, int_tex & cs->meta.int_dep, sint_tex & cs->meta.int_dep, 0);
        g_variants++;
    }
    const CvkPipe *pp = cvk_pipe_compute(cs);
    if (!pp) {
        g_skipped_pipe++;
        return 0;
    }
    const CvkShader *sh[6] = {NULL, NULL, NULL, NULL, NULL, cs};
    CvkProgram *const prog[6] = {NULL, NULL, NULL, NULL, NULL, p};
    cvk_pass_end(cmd, pass);
    cvk_bind_prepare(cmd, pass, pp->lay, &b);
    VkDescriptorSet sets[CVK_SETS];
    uint32_t dyn_offs[64], ndyn = 0;
    if (!cvk_bind_sets(pp->lay, s, prog, sh, &b, sets, dyn_offs, &ndyn)) return 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pp->pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pp->lay->layout, 0, (uint32_t)pp->lay->nsets, sets,
                            ndyn, dyn_offs);
    vkCmdDispatch(cmd, groups[0], groups[1], groups[2]);
    VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL,
                         0, NULL);
    cvk_bind_done(pp->lay, sh, &b);
    g_dispatches++;
    return 1;
}

void cvk_comp_report(FILE *out) {
    fprintf(out, "cvk: dispatches %ld; skipped: %ld program not ready / failed, %ld pipeline; variants %ld\n", g_dispatches,
            g_skipped_prog, g_skipped_pipe, g_variants);
}
