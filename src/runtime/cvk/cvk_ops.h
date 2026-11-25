/*
 * CerezaPC cvk — the blobs of recorded operations (written by cvk_cmd.c, read by cvk_exec.c).
 * Linux First: POSIX / C11. Budget: <= 120 lines.
 */
#ifndef CEREZA_CVK_OPS_H
#define CEREZA_CVK_OPS_H

#include "cvk_internal.h"

/* CVK_OP_SET_RTS: the targets as bound (textures resolved when recorded) */
typedef struct {
    int count;
    CvkTex *col[8];
    NvnVkTexView cview[8];
    uint8_t has_cview[8];
    CvkTex *depth;
    NvnVkTexView dview;
    uint8_t has_dview;
} CvkRtsBlob;

/* CVK_OP_CLEAR_COLOR: a[0] target index, a[1] channel mask; blob: 16 bytes of float / int / uint colour.
 * CVK_OP_CLEAR_DS:    a[0] depth (float bits), a[1] depth mask, a[2] stencil value, a[3] stencil mask.
 * CVK_OP_CALL:        a[0] handle count; blob: the NVNcommandHandle values. */

/* cvk_cmd.c: appends an operation to the command buffer whose guest address is cmd (ignored when not recording) */
void cvk_rec_op(uint64_t cmd, uint32_t op, const uint64_t *a, int na, const void *blob, uint32_t nblob);

#endif /* CEREZA_CVK_OPS_H */
