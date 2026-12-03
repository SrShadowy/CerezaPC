/* The Maxwell opcode tables (contract: mx_ops.h), defined once for the whole translator. The rows themselves are
 * generated: mx_ops_list.inc and mx_ops_match.inc. */
#include "mx_ops.h"

const char *const mx_op_name[MXOP_COUNT] = {
#define MXOP(id, name) name,
#include "mx_ops_list.inc"
#undef MXOP
};

const MxOpMatch mx_op_table[] = {
#define MXOP_MATCH(mask, value, id) {mask, value, MXOP_##id},
#include "mx_ops_match.inc"
#undef MXOP_MATCH
};

const size_t mx_op_table_count = sizeof mx_op_table / sizeof mx_op_table[0];
