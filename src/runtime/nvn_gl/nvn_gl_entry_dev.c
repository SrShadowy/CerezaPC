/*
 * CerezaPC NVN OpenGL Backend — NVN Device, Programs & Samplers
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ================================================================ the NVN entry points */
static void n_nop(Ctx *c) { (void)c; }
static void n_true(Ctx *c) { RET(1); }
static void n_zero(Ctx *c) { RET(0); }

/* ---- device */
static void dev_origin_mode(Ctx *c) { g_origin_mode = (int)A1; }
static void dev_depth_mode(Ctx *c) { g_depth_mode = (int)A1; }
/* The real values (close5; until then this port gave textureID | samplerID << 32 and the bare ID for the other three):
 *   nvnDeviceGetTextureHandle [sdk 0x41bc80]         sign-extended 32-bit (textureID | samplerID << 20), then bit 32 set
 *   nvnDeviceGetTexelFetchHandle [0x41bc70]          sign-extended textureID, bit 32 set
 *   nvnDeviceGetImageHandle [0x41bc00]               sign-extended textureID */
static void dev_texture_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)((uint32_t)A1 | (uint32_t)A2 << 20) | 0x100000000ull); }   /* (device, textureID, samplerID) */
static void dev_texel_fetch_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)(uint32_t)A1 | 0x100000000ull); }
static void dev_image_handle(Ctx *c) { RET((uint64_t)(int64_t)(int32_t)(uint32_t)A1); }

/* ---- programs */
static volatile LONG g_prog_serial;
static void prog_initialize(Ctx *c) {
    Prog *p = hnew(A0, K_PROG, sizeof(Prog));
    p->serial = (int)InterlockedIncrement(&g_prog_serial);
    p->guest = A0;
    RET(1);
}
static void prog_finalize(Ctx *c) {
    gl_barrier();
    Prog *p = hobj(A0, K_PROG);
    if (!p) return;
    InterlockedExchange(&p->dead, 1);
    wr32(A0 + 8, 0);
    nvn_label_drop(A0);
    defer_free(K_PROG, p);
}
/* Debug aid WT_SHADERDUMP_ALL=<dir>: every shader stage handed to nvnProgramSetShaders, whole, as <dir>/s<program>_<i>.mxd for the
 * offline harness (mxtest.exe). File: "MXD1", u32 program serial, u32 index in the call, u32 control bytes, u32 data bytes, then the
 * control section (at least up to +0x720, plus the assembly text if any) and the code section (header + code + constants). */
/* [witchtime] A compute stage's machine code starts at data + control +0x708: 0 for bare code, 0x100 behind B3's 0x12345679
 * header (graphics stages: 0x30, behind 0x12345678 and the program header). The constants' offset (control +0x700) is from
 * the data's start; it is kept relative to the code, which is what the compute paths add it to. */
static void compute_code(Stage *st, uint64_t control, uint64_t data) {
    uint32_t off = rd32(control + 0x708);
    if (off >= (1u << 20)) off = 0;
    st->code = P(data + off);
    memcpy(st->ctl, P(control + 0x6f0), 32);
    if (st->ctl[4] >= off) st->ctl[4] -= off;
}
static void dump_stage_all(int serial, int index, uint64_t control, uint64_t data) {
    static const char *dir;
    static volatile LONG init;
    if (!init) { dir = getenv("WT_SHADERDUMP_ALL"); InterlockedExchange(&init, 1); }
    if (!dir || !control) return;
    uint32_t text_off = rd32(control + 0x14), text_len = rd32(control + 0x18), ctl_len = 0x720, data_len = 0;
    if (text_len && text_len < (1u << 20) && text_off < (1u << 20) && text_off + text_len > ctl_len) ctl_len = text_off + text_len;
    { uint32_t tail = rd32(control + 0x20); if (tail && tail < (1u << 20) && tail + 0x400 > ctl_len) ctl_len = tail + 0x400; }      /* the block after the text */
    if (data) {
        uint32_t code_len = rd32(control + 0x6f8), c_size = rd32(control + 0x6fc), c_off = rd32(control + 0x700), total = rd32(control + 0x704);
        if (code_len < (4u << 20)) data_len = 0x30 + code_len;
        if (c_off < (4u << 20) && c_size < (1u << 20) && c_off + c_size > data_len) data_len = c_off + c_size;
        if (total > data_len && total < (8u << 20)) data_len = total;
    }
    char path[300];
    snprintf(path, sizeof path, "%s/s%05d_%d.mxd", dir, serial, index);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    uint32_t head[5] = {0x3144584du, (uint32_t)serial, (uint32_t)index, ctl_len, data_len};
    fwrite(head, 4, 5, f);
    fwrite(P(control), 1, ctl_len, f);
    if (data_len) fwrite(P(data), 1, data_len, f);
    fclose(f);
}

/* nvnProgramSetShaders, guest thread (P3 round 4): one job that makes the program's vertex and fragment stage ready (binaries
 * compiled when missing) and has the driver do its first-draw work for the pair. Returns 0 when it does not apply (the
 * stages are then handed to the workers one by one, as before). After start-up the caller is held until the workers
 * have nothing left, so a fighter or stage that is loaded is ready when its loading ends. */
static int pw_queue_prog(Prog *p) {
    int m = pw_mode();
    Stage *v = &p->st[0], *f = &p->st[1];
    if (!m || g_shd_mode <= 0 || !g_shw_n || g_shw_ctx_failed || (m < 2 && g_st.frames < 300) || GetCurrentThreadId() == g_render_tid) return 0;
    if (!(v->code && v->code_len > 0 && v->glsl_state == 0) || p->st[2].state || p->st[3].state || p->st[4].state) return 0;
    int has_f = f->code && f->code_len > 0 && f->glsl_state == 0;
    if (f->state && !has_f) return 0;
    uint32_t vc = v->ctl[3] && v->ctl[4] ? v->ctl[3] : 0, fc = has_f && f->ctl[3] && f->ctl[4] ? f->ctl[3] : 0;
    size_t need = (size_t)v->code_len + vc + (has_f ? (size_t)f->code_len + fc : 0);
    ShJob *j = calloc(1, sizeof *j + need);
    uint8_t *d = j->data;
    j->stage = 3; j->code_len = v->code_len; j->cdata_size = vc; j->key[0] = has_f ? (uint32_t)f->code_len : 0; j->key[1] = fc;
    memcpy(d, v->code, (size_t)v->code_len); d += v->code_len;
    if (vc) { memcpy(d, v->code - 0x30 + v->ctl[4], vc); d += vc; }
    if (has_f) { memcpy(d, f->code, (size_t)f->code_len); d += f->code_len; if (fc) memcpy(d, f->code - 0x30 + f->ctl[4], fc); }
    uint64_t h = sh_hash(0x5041495257ULL ^ (uint64_t)j->code_len ^ ((uint64_t)j->key[0] << 32), j->data, need);
    if (!h) h = 1;
    memcpy(&j->key[2], &h, 8);
    int seen = 0;
    EnterCriticalSection(&g_shw_lock);
    unsigned k = (unsigned)(h >> 20) & 16383;
    for (int probe = 0; probe < 64; probe++, k = (k + 1) & 16383) { if (g_pw_qseen[k] == h) { seen = 1; break; } if (!g_pw_qseen[k]) { g_pw_qseen[k] = h; break; } }
    LeaveCriticalSection(&g_shw_lock);
    if (seen) free(j); else { InterlockedIncrement64(&g_pw_progs); pw_enqueue(j); }
    static int nowait = -1;
    if (nowait < 0) nowait = getenv("WT_SHADER_NOWAIT") != NULL;
    if (!nowait && g_st.frames >= 300 && g_shw_queued != g_shw_done) {
        LONG64 t0 = pf_now(), freq = 0;
        { LARGE_INTEGER q; QueryPerformanceFrequency(&q); freq = q.QuadPart; }
        while (g_shw_queued != g_shw_done && pf_now() - t0 < 30 * freq) Sleep(1);
        InterlockedExchangeAdd64(&g_shw_held_ticks, pf_now() - t0); InterlockedIncrement64(&g_shw_held);
    }
    return 1;
}
/* nvnMemoryPoolInitialize (nvn_stub.c), guest thread. The game lays a pool over the code section of each "BNSH" shader
 * container when it sets the container up (loading), long before it makes the first program of it: the Vulkan back end
 * scans the container then (nvn_vk_m4.c). */
void nvn_front_pool_made(uint64_t memory, uint64_t size) { if (g_rb == &rb_vk && memory && size >= 0x40 && (memory >> 28) != 0x710 && rd32(memory) == 0x12345678u) nvn_vk_container_seen(memory, memory); }      /* such a pool begins with the code section of a stage (its magic); a search below every other pool cost 0.2 s each (measured) */
/* nvnProgramSetShaders(program, count, const NVNshaderData *): { u64 data (GPU address), const void *control }.
 * control: magic 0x98761234, offset of the NV_gpu_program5 text at +0x14, its length at +0x18. */
_Thread_local long long nvn_setsh_part[8];
static void prog_set_shaders_(Ctx *c);
static void prog_set_shaders(Ctx *c) {             /* session 8: the call timed part by part; a line for every call over 2 ms (WT_VK_SETSH_LOG=<ms> changes the limit, 0 = no lines) */
    static int lim = -1; static LONG nl; static LONG64 fq;
    if (lim < 0) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); fq = f.QuadPart; lim = getenv("WT_VK_SETSH_LOG") ? atoi(getenv("WT_VK_SETSH_LOG")) : 2; }
    if (!lim || g_rb != &rb_vk) { prog_set_shaders_(c); return; }
    memset(nvn_setsh_part, 0, sizeof nvn_setsh_part);
    uint64_t guest = A0, ra = c->x[30];
    LONG64 t0 = pf_now();
    prog_set_shaders_(c);
    LONG64 t = pf_now() - t0;
    if (t * 1000 > (LONG64)lim * fq && (InterlockedIncrement(&nl) <= 400 || (t * 1000 > 20 * fq && nl <= 4000))) {      /* session 10: a call over 20 ms is logged after the first 400 lines too (Intel: the lines were used up at loading) */
        long long *q = nvn_setsh_part;
#define SETSH_MS(x) ((double)(x) * 1000.0 / (double)fq)
        printf("nvn_setsh: frame %lld, program object %llx (called from %llx): %.1f ms | barrier %.1f | container %.1f (search %.1f, copy or walk %.1f) | program_set %.1f (hash + job copy %.1f, lock %.1f, HELD %.1f) | rest %.1f\n",
               nvn_front_frame_next(), (unsigned long long)guest, (unsigned long long)ra, SETSH_MS(t), SETSH_MS(q[0]), SETSH_MS(q[1]), SETSH_MS(q[2]), SETSH_MS(q[3]), SETSH_MS(q[4]), SETSH_MS(q[5]), SETSH_MS(q[6]), SETSH_MS(q[7]), SETSH_MS(t - q[0] - q[1] - q[4]));
        fflush(stdout);
    }
}
static void prog_set_shaders_(Ctx *c) {
    static int nlog, nlog2;
    { LONG64 tb = pf_now(); gl_barrier(); nvn_setsh_part[0] += pf_now() - tb; }
    Prog *p = hobj(A0, K_PROG);
    int count = (int)A1;
    uint64_t stride = strstr(hostfn_current_name(), "Ext") ? 24 : 16;      /* the Ext variant has a third pointer per shader */
    InterlockedIncrement(&g_setshaders_calls);
    if (!p) { p = hnew(A0, K_PROG, sizeof(Prog)); p->serial = (int)InterlockedIncrement(&g_prog_serial); p->guest = A0; }
    for (int s = 0; s < 6; s++) if (p->st[s].state == 1 || p->st[s].state == 4) { free(p->st[s].text); p->st[s].text = NULL; p->st[s].state = 0; }
    for (int i = 0; i < count && i < 6 && A2; i++) {
        uint64_t control = rd64(A2 + (uint64_t)i * stride + 8);
        if (!control || rd32(control) != 0x98761234u) { logf_limited(&nlog, 10, "nvn_gl: %s: shader %d of program #%d has no recognisable control section\n", hostfn_current_name(), i, p->serial); continue; }
        uint64_t data = rd64(A2 + (uint64_t)i * stride);
        dump_stage_all(p->serial, i, control, data);
        {   static int diag = -1; static LONG nd;      /* WT_SHADER_SRC_LOG=<n>: where the first n heap-held stages come from (guest return addresses, the memory around the control section) */
            if (diag < 0) diag = getenv("WT_SHADER_SRC_LOG") ? atoi(getenv("WT_SHADER_SRC_LOG")) : 0;
            if (diag && (control >> 28) != 0x710 && InterlockedIncrement(&nd) <= diag) {
                uint64_t fp = c->x[29], ra1 = fp ? rd64(fp + 8) : 0, fp2 = fp ? rd64(fp) : 0, ra2 = fp2 ? rd64(fp2 + 8) : 0, fp3 = fp2 ? rd64(fp2) : 0, ra3 = fp3 ? rd64(fp3 + 8) : 0, pg = control & ~0xffffull;
                printf("shader-src: frame %lld program #%d stage %d of %d: control %llx data %llx (third pointer %llx) | called from %llx <- %llx <- %llx <- %llx | 64K base: %08x %08x %08x %08x %08x %08x %08x %08x | before control: %016llx %016llx %016llx %016llx | data: %08x %08x %08x %08x\n", nvn_front_frame_next(), p->serial, i, count,
                       (unsigned long long)control, (unsigned long long)data, (unsigned long long)(stride == 24 ? rd64(A2 + (uint64_t)i * stride + 16) : 0), (unsigned long long)c->x[30], (unsigned long long)ra1, (unsigned long long)ra2, (unsigned long long)ra3,
                       rd32(pg), rd32(pg + 4), rd32(pg + 8), rd32(pg + 12), rd32(pg + 16), rd32(pg + 20), rd32(pg + 24), rd32(pg + 28),
                       (unsigned long long)rd64(control - 32), (unsigned long long)rd64(control - 24), (unsigned long long)rd64(control - 16), (unsigned long long)rd64(control - 8), data ? rd32(data) : 0, data ? rd32(data + 4) : 0, data ? rd32(data + 8) : 0, data ? rd32(data + 12) : 0);
                fflush(stdout);
            }
        }
        static const int8_t stage_of_type[16] = {-1, 0, 3, 4, 2, 1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
        if (rd32(control + 0x18)) {
            InterlockedIncrement(&g_with_text);
            prog_add_stage(p, P(control + rd32(control + 0x14)), (int)rd32(control + 0x18), p->serial);
            if (data && rd32(data) == 0x12345678u) {                  /* the machine code is there as well */
                int s2 = stage_of_type[(rd32(data + 0x30) >> 10) & 15], len2 = (int)rd32(control + 0x6f8);
                if (s2 >= 0 && s2 < 2 && p->st[s2].state == 1 && len2 > 0 && len2 < (4 << 20)) { p->st[s2].code = P(data + 0x30); p->st[s2].code_len = len2; p->st[s2].glsl_state = 0; memcpy(p->st[s2].ctl, P(control + 0x6f0), 32); }
            }
            /* V1 M3: a compute program with assembly text (the five built into the exe) also carries its machine code; the
             * Vulkan back end runs that (no NV assembly there), OpenGL only with WT_COMPUTE_MC=1 (translator check). */
            if (rd32(control + 0x714) == 5 && data && p->st[5].state == 1) {
                static int ncl;
                int len = (int)rd32(control + 0x6f8);
                logf_limited(&ncl, 8, "nvn_gl: program #%d: compute stage with assembly text and %d bytes of machine code: %08x %08x %08x %08x, work group %u x %u x %u\n", p->serial, len,
                             rd32(data), rd32(data + 4), rd32(data + 8), rd32(data + 12), rd32(control + 0x748), rd32(control + 0x74c), rd32(control + 0x750));
                for (int k = 0; k < 3; k++) p->st[5].local[k] = rd32(control + 0x748 + (uint64_t)k * 4);
                p->st[5].smem_bytes = rd32(control + 0x754); p->st[5].lmem_bytes = rd32(control + 0x758);
                if (len > 0 && len < (4 << 20)) { compute_code(&p->st[5], control, data); p->st[5].code_len = len; p->st[5].glsl_state = 0; }
            }
            continue;
        }
        /* No assembly text: only Maxwell machine code. data: magic 0x12345678, program header (0x50 bytes) at +0x30, then 64-bit
         * instruction words; control +0x6f8 = size of the instructions in bytes. Header word 0 bits 10..13 = stage (1 vertex,
         * 2 tess control, 3 tess evaluation, 4 geometry, 5 fragment). */
        InterlockedIncrement(&g_without_text);
        if (rd32(control + 0x714) == 5 && data) {                     /* compute stage (control +0x714 = NVN shader stage) */
            static int ncl;
            int len = (int)rd32(control + 0x6f8);
            logf_limited(&ncl, 40, "nvn_gl: program #%d: compute stage as machine code, %d bytes, data %llx: %08x %08x %08x %08x | +0x30: %08x %08x %08x %08x\n", p->serial, len, (unsigned long long)data,
                         rd32(data), rd32(data + 4), rd32(data + 8), rd32(data + 12), rd32(data + 0x30), rd32(data + 0x34), rd32(data + 0x38), rd32(data + 0x3c));
            for (int k = 0; k < 3; k++) p->st[5].local[k] = rd32(control + 0x748 + (uint64_t)k * 4);      /* work group size */
            p->st[5].smem_bytes = rd32(control + 0x754); p->st[5].lmem_bytes = rd32(control + 0x758);
            if (len > 0 && len < (4 << 20)) { compute_code(&p->st[5], control, data); p->st[5].code_len = len; p->st[5].state = 4; p->st[5].dumped = 0; p->st[5].glsl_state = 0; }
            continue;
        }
        if (!data || rd32(data) != 0x12345678u) { logf_limited(&nlog2, 10, "nvn_gl: program #%d shader %d: no text and no recognisable code section\n", p->serial, i); continue; }
        int s = stage_of_type[(rd32(data + 0x30) >> 10) & 15], len = (int)rd32(control + 0x6f8);
        if (s < 0 || len <= 0 || len > (4 << 20)) { logf_limited(&nlog2, 10, "nvn_gl: program #%d shader %d: unexpected program header %08x, code size %d\n", p->serial, i, rd32(data + 0x30), len); continue; }
        p->st[s].code = P(data + 0x30); p->st[s].code_len = len; p->st[s].state = 4; p->st[s].dumped = 0; p->st[s].glsl_state = 0; memcpy(p->st[s].ctl, P(control + 0x6f0), 32);
        if (s == 4) memcpy(p->st[4].tess, P(control + 0x738), 16);      /* [witchtime] GLSLC tessellation info: primitive mode, spacing, point mode, vertex order (mx_translate.h) */
    }
    if (g_rb == &rb_vk) { LONG64 tb = pf_now(); nvn_vk_program_set(p); nvn_setsh_part[4] += pf_now() - tb; RET(1); return; }       /* V1 M4: the stages go to the Vulkan workers at once (nvn_vk_m4.c) */
    if (!pw_queue_prog(p))
    for (int s = 0; s < 2; s++) {              /* P3: have the driver's binary ready before the first draw */
        Stage *st = &p->st[s];
        if (st->code && st->code_len > 0 && st->glsl_state == 0)
            shd_prewarm(s, st->code, st->code_len, st->ctl[3] && st->ctl[4] ? st->code - 0x30 + st->ctl[4] : NULL, st->ctl[3]);
    }
    RET(1);
}

/* ---- samplers */
static void smpb_defaults(Ctx *c) {
    SamplerParams p;
    memset(&p, 0, sizeof p);
    p.min = 1; p.mag = 1; p.ws = p.wt = p.wr = 7; p.lodmax = 1000.0f; p.aniso = 1.0f; p.cfunc = 2;
    memcpy(P(A0), &p, sizeof p);
}
#define SMP ((SamplerParams *)P(A0))
static void smpb_minmag(Ctx *c) { SMP->min = (uint8_t)A1; SMP->mag = (uint8_t)A2; }
static void smpb_wrap(Ctx *c) { SMP->ws = (uint8_t)A1; SMP->wt = (uint8_t)A2; SMP->wr = (uint8_t)A3; }
static void smpb_lodclamp(Ctx *c) { SMP->lodmin = F0; SMP->lodmax = F1; }
static void smpb_lodbias(Ctx *c) { SMP->bias = F0; }
static void smpb_compare(Ctx *c) { SMP->cmode = (uint8_t)A1; SMP->cfunc = (uint8_t)A2; }
static void smpb_border(Ctx *c) { if (A1) memcpy(SMP->border, P(A1), 16); }
static void smpb_aniso(Ctx *c) { SMP->aniso = F0; }
static void smpb_reduction(Ctx *c) { SMP->reduction = (uint8_t)A1; }
static void smp_initialize(Ctx *c) { memcpy(P(A0), P(A1), sizeof(SamplerParams)); RET(1); }
static void spool_initialize(Ctx *c) {                 /* (pool, memoryPool, offset, numDescriptors) */
    SamplerPool *sp = hnew(A0, K_SPOOL, sizeof *sp);
    sp->count = (int)A3 > 0 ? (int)A3 : 0; sp->mempool = A1; sp->offset = A2;
    sp->e = calloc((size_t)sp->count + 1, sizeof *sp->e);
    sp->used = calloc((size_t)sp->count + 1, 1);
    RET(1);
}
static void spool_register(Ctx *c) {                   /* (pool, id, sampler) or (pool, id, samplerBuilder): same contents */
    gl_barrier();
    SamplerPool *sp = hobj(A0, K_SPOOL);
    if (!sp || (uint32_t)A1 >= (uint32_t)sp->count || !A2) return;
    AcquireSRWLockExclusive(&g_pool_lock);
    memcpy(&sp->e[(uint32_t)A1], P(A2), sizeof(SamplerParams));
    sp->used[(uint32_t)A1] = 1;
    ReleaseSRWLockExclusive(&g_pool_lock);
}
