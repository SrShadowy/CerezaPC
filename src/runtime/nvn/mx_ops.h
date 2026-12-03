/* Maxwell (NVN shader) opcodes: the contract of the decoder. The data was generated once (gen_mxops.py, not in this
 * repository, from suyu frontend/maxwell/maxwell.inc) into mx_ops_list.inc (identifiers and names) and
 * mx_ops_match.inc (decoding patterns); the tables are defined once, in mx_ops.c. */
#ifndef MX_OPS_H
#define MX_OPS_H

#include <stddef.h>

enum {
#define MXOP(id, name) MXOP_##id,
#include "mx_ops_list.inc"
#undef MXOP
    MXOP_COUNT
};

typedef struct { unsigned long long mask, value; unsigned short op; } MxOpMatch;

extern const char *const mx_op_name[MXOP_COUNT];      /* printed name of every opcode */
extern const MxOpMatch mx_op_table[];                 /* most specific pattern first: the first match wins */
extern const size_t mx_op_table_count;

#endif
