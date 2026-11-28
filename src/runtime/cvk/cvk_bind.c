/*
 * CerezaPC cvk — the resources of the bound stages: textures, storage images, constant and storage buffers, descriptor
 * sets. Shared by draws (cvk_draw.c) and dispatches (cvk_comp.c).
 * Linux First: POSIX / C11. Budget: <= 350 lines (domain module).
 *
 * Constant buffers of stage s: c0 = zeros (compute only: the translator turns the descriptor words it reads into
 * tags), c1 = the stage's own constants, c2 = the texture table (words 96 + 4u: width, height, depth or layers,
 * levels | 3D << 16 of unit u, read by TXQ), c3 + k = uniform buffer k. Storage buffer k: the game's bound range
 * (lesson 1 of cvk.h); a stage that writes storage buffers gets copies that go back to guest memory (lesson 2).
 * Storage images are in GENERAL layout and count as drawn by the GPU after the stage ran.
 */
#include <string.h>

#include "cvk_draw.h"

#define CVK_DESC_SETS 2048

typedef struct {
    VkDescriptorPool pool[64];
    int npool, curpool;
} BindSlot;

static BindSlot g_slot[CVK_EXEC_SLOTS];
static int g_bslot;
static long g_dummy_tex, g_dummy_img, g_feedback, g_no_buffer;

/* ---- descriptor pools: reset after the submit's wait */
static VkDescriptorPool pool_make(void) {
    VkDescriptorPoolSize sz[3] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, CVK_DESC_SETS * 12},
                                  {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, CVK_DESC_SETS * 12},
                                  {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, CVK_DESC_SETS}};
    VkDescriptorPoolCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = CVK_DESC_SETS * 2,
                                     .poolSizeCount = 3, .pPoolSizes = sz};
    VkDescriptorPool p = VK_NULL_HANDLE;
    vkCreateDescriptorPool(g_cvk.dev, &ci, NULL, &p);
    return p;
}

static int sets_alloc(const CvkLayout *l, VkDescriptorSet out[CVK_SETS]) {
    BindSlot *bs = &g_slot[g_bslot];
    for (;;) {
        if (bs->curpool == bs->npool) {
            if (bs->npool == 64 || !(bs->pool[bs->npool] = pool_make())) return 0;
            bs->npool++;
        }
        VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                          .descriptorPool = bs->pool[bs->curpool], .descriptorSetCount = (uint32_t)l->nsets, .pSetLayouts = l->set};
        if (vkAllocateDescriptorSets(g_cvk.dev, &ai, out) == VK_SUCCESS) return 1;
        bs->curpool++;
    }
}

void cvk_bind_slot(int slot) {
    g_bslot = slot >= 0 && slot < CVK_EXEC_SLOTS ? slot : 0;
}

void cvk_bind_reset_slot(int slot) {
    if (slot < 0 || slot >= CVK_EXEC_SLOTS) return;
    BindSlot *bs = &g_slot[slot];
    for (int i = 0; i < bs->npool; i++) vkResetDescriptorPool(g_cvk.dev, bs->pool[i], 0);
    bs->curpool = 0;
}

void cvk_bind_reset(void) {
    cvk_bind_reset_slot(g_bslot);
}

static int resolve(const CvkDrawState *s, uint64_t handle, CvkTexBind *b) {
    uint32_t id = (uint32_t)handle & 0xfffffu, smp = ((uint32_t)handle >> 20) & 0xfffu;
    if (!s->tpool || id >= s->tpool->count || !s->tpool->tex[id]) {
        b->t = NULL;
        b->smp = VK_NULL_HANDLE;
        return 0;
    }
    b->t = s->tpool->tex[id];
    b->v = s->tpool->view[id];
    b->has_v = b->v.set != 0;
    b->smp = s->spool && smp < s->spool->count ? s->spool->vk[smp] : VK_NULL_HANDLE;
    return 1;
}

/* 1 unsigned, 2 signed integer texels as the shader reads them (a stencil view is unsigned) */
static int int_kind(const CvkTexBind *b) {
    int nf = b->has_v && (b->v.set & 4) ? b->v.format : b->t->format;
    int ds = b->has_v && (b->v.set & 0x10) ? b->v.dsmode : b->t->dsmode;
    if ((nf == 0x35 || nf == 0x36) && ds == 1) return 1;
    if ((nf >= 0x01 && nf <= 0x30) || (nf >= 0x6D && nf <= 0x78)) {
        int i = nf >= 0x6D ? nf - 0x6D : (nf - 1) % 12;
        return (i == 2 || i == 7 || i == 10) ? 1 : (i == 3 || i == 8 || i == 11) ? 2 : 0;
    }
    return nf == 0x3E ? 1 : 0;
}

void cvk_bind_resolve(const CvkDrawState *s, int st, uint32_t tex_mask, uint32_t img_mask, CvkBound *b,
                      uint32_t *int_tex, uint32_t *sint_tex) {
    *int_tex = *sint_tex = 0;
    for (uint32_t m = tex_mask; m; m &= m - 1) {
        int u = __builtin_ctz(m);
        if (!resolve(s, s->tex[st][u], &b->tex[st][u])) continue;
        int k = int_kind(&b->tex[st][u]);
        if (k) *int_tex |= 1u << u;
        if (k == 2) *sint_tex |= 1u << u;
    }
    for (uint32_t m = img_mask & 0xffu; m; m &= m - 1) {
        int k = __builtin_ctz(m);
        resolve(s, s->img[st][k], &b->img[st][k]);
    }
}

static int target_of(const char *type) {
    const char *b = strstr(type, "sampler");
    b = b ? b + 7 : "2D";
    if (!strncmp(b, "CubeArray", 9)) return 9;
    if (!strncmp(b, "Cube", 4)) return 8;
    if (!strncmp(b, "2DArray", 7)) return 4;
    if (!strncmp(b, "1DArray", 7)) return 3;
    if (!strncmp(b, "3D", 2)) return 2;
    if (!strncmp(b, "1D", 2)) return 0;
    return 1;
}

/* the view for a sampler binding; NULL (a stand-in follows) for a missing texture or one of another shape */
static VkImageView tex_view(CvkTexBind *b, const char *type) {
    if (!b->t) return VK_NULL_HANDLE;
    NvnVkTexView v = b->has_v ? b->v : (NvnVkTexView){0};
    int want = target_of(type), have = b->t->target;
    if ((want == 2) != (have == 2) || ((want == 8 || want == 9) && have != 8 && have != 9)) return VK_NULL_HANDLE;
    v.set |= 0xa0;
    v.target = (uint8_t)want;
    return cvk_tex_view(b->t, &v);
}

/* uploads and layout changes, which cannot run inside a pass: the pass is ended first when one is needed */
static void need_layout(VkCommandBuffer cmd, CvkPass *pass, CvkTex *t, VkImageLayout layout) {
    uint32_t gen = cvk_buf_submit_gen();
    if (t->layout == layout && t->filled && (t->watch_gen == gen || !cvk_watch_written(t->addr, t->size, t->seen))) {
        t->watch_gen = gen;
        return;
    }
    cvk_pass_end(cmd, pass);
    cvk_tex_sync(cmd, t);
    cvk_tex_layout(cmd, t, layout);
}

/* the texture and image sets: 1 and 3 (cvk_sh.h CVK_SET_OF) */
void cvk_bind_prepare(VkCommandBuffer cmd, CvkPass *pass, const CvkLayout *l, CvkBound *b) {
    for (int set = 1; set < l->nsets; set += 2) {
        for (int i = 0; i < l->nb[set]; i++) {
            const CvkBinding *x = &l->b[set][i];
            CvkTexBind *tb = x->kind == CVK_B_TEX ? &b->tex[x->stage][x->index] : &b->img[x->stage][x->index];
            if (!tb->t) continue;
            if (cvk_pass_uses(pass, tb->t)) {
                tb->t = NULL;
                g_feedback++;
                continue;
            }
            VkImageLayout want = x->kind == CVK_B_TEX ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL;
            need_layout(cmd, pass, tb->t, want);
        }
    }
}

void cvk_bind_done(const CvkLayout *l, const CvkShader *const sh[6], CvkBound *b) {
    for (int set = 1; set < l->nsets; set += 2) {
        for (int i = 0; i < l->nb[set]; i++) {
            const CvkBinding *x = &l->b[set][i];
            if (x->kind != CVK_B_IMAGE || !(sh[x->stage]->meta.images_written >> x->index & 1)) continue;
            if (b->img[x->stage][x->index].t) cvk_tex_drawn(b->img[x->stage][x->index].t);
        }
    }
}

static void c2_table(const CvkDrawState *s, int st, uint32_t tex_mask, uint32_t *w) {
    memset(w, 0, 224 * 4);
    for (uint32_t m = tex_mask; m; m &= m - 1) {
        int u = __builtin_ctz(m);
        CvkTexBind b;
        if (!resolve(s, s->tex[st][u], &b)) continue;
        int l0 = b.has_v && (b.v.set & 1) && b.v.lvl0 > 0 && b.v.lvl0 < b.t->levels ? b.v.lvl0 : 0;   /* the view's base */
        int nl = b.has_v && (b.v.set & 1) && b.v.nlvl > 0 ? b.v.nlvl : b.t->levels - l0;
        w[8 + 2 * u] = (uint32_t)s->tex[st][u];
        w[96 + 4 * u] = (uint32_t)(b.t->width >> l0 ? b.t->width >> l0 : 1);
        w[97 + 4 * u] = (uint32_t)(b.t->height >> l0 ? b.t->height >> l0 : 1);
        w[98 + 4 * u] = (uint32_t)(b.t->target == 2 ? b.t->depth : b.t->L.layers);
        w[99 + 4 * u] = (uint32_t)nl | (b.t->target == 2 ? 1u << 16 : 0u);
    }
}

static int buffer_of(const CvkDrawState *s, const CvkProgram *p, const CvkShader *sh, const CvkBinding *x, CvkSpan *out) {
    int st = x->stage;
    if (x->kind == CVK_B_SSBO) {
        const CvkRange *r = &s->ssbo[st][x->index];
        return (sh->meta.ssbo_written >> x->index & 1) ? cvk_buf_copy_w(r->addr, r->size, out) : cvk_buf_copy(r->addr, r->size, out);
    }
    if (x->index == 0) return cvk_buf_dummy(out);
    if (x->index == 1) return p && p->st[st].cdata && cvk_buf_copy(p->st[st].cdata, p->st[st].cdata_size, out);
    if (x->index == 2) {
        uint32_t *w = cvk_buf_alloc(224 * 4, out);
        if (w) c2_table(s, st, sh ? sh->meta.tex_units : 0xffffffffu, w);
        return w != NULL;
    }
    if (x->index >= 3 && x->index < 17) return cvk_buf_copy(s->ubo[st][x->index - 3].addr, s->ubo[st][x->index - 3].size, out);
    return 0;
}

static VkDescriptorImageInfo image_info(const CvkBinding *x, const CvkShader *sh, CvkBound *b) {
    if (x->kind == CVK_B_IMAGE) {
        CvkTexBind *tb = &b->img[x->stage][x->index];
        VkImageView v = tb->t ? cvk_tex_storage(tb->t, tb->has_v ? &tb->v : NULL, sh->meta.image_type[x->index]) : VK_NULL_HANDLE;
        if (!v) g_dummy_img++;                           /* shortcut: no stand-in storage image yet (none needed so far) */
        return (VkDescriptorImageInfo){VK_NULL_HANDLE, v, VK_IMAGE_LAYOUT_GENERAL};
    }
    const char *type = sh->meta.smp[x->smp].type;
    CvkTexBind *tb = &b->tex[x->stage][x->index];
    VkImageView v = tex_view(tb, type);
    if (!v) {
        v = cvk_dummy_view(type);
        g_dummy_tex++;
    }
    VkSampler smp = tb->smp ? tb->smp : cvk_dummy_sampler(sh->meta.smp[x->smp].shadow);
    return (VkDescriptorImageInfo){smp, v, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
}

/* sets of kind 0 (even) hold buffers, kind 1 (odd) textures and images (cvk_sh.h CVK_SET_OF) */
int cvk_bind_sets(const CvkLayout *l, const CvkDrawState *s, CvkProgram *const prog[6], const CvkShader *const sh[6],
                  CvkBound *b, VkDescriptorSet sets[CVK_SETS]) {
    if (!sets_alloc(l, sets)) return 0;
    VkWriteDescriptorSet w[CVK_SETS * 64];
    VkDescriptorBufferInfo bi[CVK_SETS * 64];
    VkDescriptorImageInfo ii[CVK_SETS * 64];
    uint32_t n = 0;
    for (int set = 0; set < l->nsets; set++) {
        for (int i = 0; i < l->nb[set]; i++) {
            const CvkBinding *x = &l->b[set][i];
            VkWriteDescriptorSet *wr = &w[n];
            *wr = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sets[set],
                                         .dstBinding = x->binding, .descriptorCount = 1};
            if (!(set & 1)) {
                CvkSpan sp;
                if (!buffer_of(s, prog[x->stage], sh[x->stage], x, &sp)) {
                    cvk_buf_dummy(&sp);
                    g_no_buffer++;
                }
                bi[n] = (VkDescriptorBufferInfo){sp.buf, sp.off, sp.size ? sp.size : 256};
                wr->descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                wr->pBufferInfo = &bi[n];
            } else {
                ii[n] = image_info(x, sh[x->stage], b);
                if (!ii[n].imageView) continue;
                wr->descriptorType = x->kind == CVK_B_IMAGE ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                                            : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                wr->pImageInfo = &ii[n];
            }
            n++;
        }
    }
    vkUpdateDescriptorSets(g_cvk.dev, n, w, 0, NULL);
    return 1;
}

void cvk_bind_report(FILE *out) {
    int pools = 0;
    for (int i = 0; i < CVK_EXEC_SLOTS; i++) pools += g_slot[i].npool;
    fprintf(out, "cvk: bindings: stand-in textures %ld, images without a view %ld, texture also a target %ld, "
                 "unbound buffers %ld; descriptor pools %d\n", g_dummy_tex, g_dummy_img, g_feedback, g_no_buffer, pools);
}
