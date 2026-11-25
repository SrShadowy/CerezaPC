/* CerezaPC: Dynamic AArch64 Address & Symbol Resolution in Guest .text (Linux First) */
#include <stdio.h>
#include <string.h>
#include "hooks_common.h"
#include "hooks_resolve.h"

/* Named AArch64 instruction bitmasks and opcodes (ARMv8-A) */
#define ARM64_RET_INSN            0xD65F03C0u
#define ARM64_BL_MASK             0xFC000000u
#define ARM64_BL_OPC              0x94000000u
#define ARM64_BL_IMM_BITS         26
#define ARM64_BL_IMM_MASK         0x03FFFFFFu

#define ARM64_MOVZ_W_1000MS_MASK  0xFFFFFFE0u
#define ARM64_MOVZ_W_1000MS_VAL   0x52A88F40u /* MOV Wd, #0x447a0000 (1000.0f) */

#define SCAN_BACK_ENTRY_BYTES     0x80u
#define TEXT_TAIL_PADDING         0x100u

static int64_t sign_extend(uint64_t val, int bits) {
    uint64_t shift = (uint64_t)(64 - bits);
    return (int64_t)(val << shift) >> shift;
}

static uint64_t decode_bl_target(uint64_t pc, uint32_t insn) {
    int64_t imm = sign_extend(insn & ARM64_BL_IMM_MASK, ARM64_BL_IMM_BITS);
    return pc + (uint64_t)(imm * 4);
}

CerezaGuestFn hooks_find_lifted_fn(uint64_t guest_va) {
    int lo = 0;
    int hi = fn_table_count - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        uint64_t addr = fn_table[mid].addr;
        if (addr == guest_va) {
            return fn_table[mid].fn;
        }
        if (addr < guest_va) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return NULL;
}

static uint64_t scan_frame_clock_fallback(uint64_t text_start, uint64_t text_end) {
    for (uint64_t pc = text_start; pc + 4 <= text_end; pc += 4) {
        uint32_t insn = rd32(pc);
        if ((insn & ARM64_MOVZ_W_1000MS_MASK) != ARM64_MOVZ_W_1000MS_VAL) {
            continue;
        }
        for (uint64_t back = 4; back <= SCAN_BACK_ENTRY_BYTES && pc >= text_start + back; back += 4) {
            if (rd32(pc - back) == ARM64_RET_INSN) {
                uint64_t candidate = (pc - back) + 4;
                if (hooks_find_lifted_fn(candidate) != NULL) {
                    return candidate;
                }
                break;
            }
        }
    }
    return 0;
}

int hooks_resolve_time_bindings(uint64_t caller_lr, uint64_t time_manager_va, CerezaTimeBindings *out) {
    if (!out || fn_table_count <= 0) {
        return 0;
    }
    memset(out, 0, sizeof(*out));

    uint64_t text_start = fn_table[0].addr;
    uint64_t text_end = fn_table[fn_table_count - 1].addr + TEXT_TAIL_PADDING;

    if (caller_lr >= text_start + 4 && caller_lr <= text_end) {
        uint32_t bl_insn = rd32(caller_lr - 4);
        if ((bl_insn & ARM64_BL_MASK) == ARM64_BL_OPC) {
            uint64_t target = decode_bl_target(caller_lr - 4, bl_insn);
            CerezaGuestFn fn = hooks_find_lifted_fn(target);
            if (fn != NULL) {
                out->frame_clock_va = target;
                out->orig_frame_clock = fn;
            }
        }
    }

    if (out->orig_frame_clock == NULL) {
        uint64_t target = scan_frame_clock_fallback(text_start, text_end);
        if (target != 0) {
            out->frame_clock_va = target;
            out->orig_frame_clock = hooks_find_lifted_fn(target);
        }
    }

    if (out->orig_frame_clock == NULL) {
        fprintf(stderr, "[WARN ] [HooksResolve] Falha ao localizar frame_clock_update_fn no guest.\n");
        return 0;
    }

    (void)time_manager_va;                     /* clock_override and the 30 fps flag: the mini-SDK (core/time.hpp) */
    out->resolved = 1;
    printf("[INFO ] [HooksResolve] frame_clock=0x%llx\n", (unsigned long long)out->frame_clock_va);
    fflush(stdout);
    return 1;
}
