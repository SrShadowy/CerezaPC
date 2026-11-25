#ifndef CEREZA_HOOKS_RESOLVE_H
#define CEREZA_HOOKS_RESOLVE_H

#include <stdint.h>
#include "runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*CerezaGuestFn)(Ctx *c);

typedef struct {
    CerezaGuestFn orig_frame_clock;
    uint64_t frame_clock_va;
    int resolved;
} CerezaTimeBindings;

/* Look up a lifted function in fn_table[] by guest virtual address. */
CerezaGuestFn hooks_find_lifted_fn(uint64_t guest_va);

/* Dynamically resolve Cereza time/frame-clock addresses from guest .text. */
int hooks_resolve_time_bindings(uint64_t caller_lr, uint64_t time_manager_va, CerezaTimeBindings *out);

#ifdef __cplusplus
}
#endif

#endif /* CEREZA_HOOKS_RESOLVE_H */
