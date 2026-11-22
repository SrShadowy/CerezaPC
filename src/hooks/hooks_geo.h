#ifndef CEREZA_HOOKS_GEO_H
#define CEREZA_HOOKS_GEO_H

#include "runtime_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

void h_morton_split32(Ctx *c);
void h_quad_walk(Ctx *c);

#ifdef __cplusplus
}
#endif

#endif /* CEREZA_HOOKS_GEO_H */
