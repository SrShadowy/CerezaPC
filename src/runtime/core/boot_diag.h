#ifndef CEREZA_BOOT_DIAG_H
#define CEREZA_BOOT_DIAG_H

#include <stdio.h>
#include "plat.h"
#include "runtime_abi.h"

void boot_prof_start(HANDLE t, Ctx *main_ctx);
void main_stack_report(void);
void boot_timeout_diag(HANDLE t, int seconds, Ctx *g_main_ctx);

#endif /* CEREZA_BOOT_DIAG_H */
