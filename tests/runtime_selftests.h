/* CerezaPC QA & Runtime Selftests
 * Isolated test harnesses moved out of hot production runtime.
 * Budget: <= 120 lines. */
#ifndef CEREZAPC_RUNTIME_SELFTESTS_H
#define CEREZAPC_RUNTIME_SELFTESTS_H

#include "runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

int bcat_selftest(Ctx *c);
int libc_selftest(Ctx *c);
int nvn_sdk_selftest(Ctx *c);
int nnfs_selftest(Ctx *c);
int nnhid_selftest(Ctx *c);
int nnhid_pad_selftest(void);
int astc_payload_selftest(void);
int close5_lead_selftest(Ctx *c);
void run_all_sdk_selftests(void);

#ifdef __cplusplus
}
#endif

#endif /* CEREZAPC_RUNTIME_SELFTESTS_H */
