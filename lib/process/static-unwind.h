/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef EXECUTE_STATIC_UNWIND_H
#define EXECUTE_STATIC_UNWIND_H
#include <stdint.h>
/* Private AMD64 exception metadata snapshot. Addresses are guest VAs,
 * metadata bound is a ceiling, and nothing here grants a callback lease. */
struct execute_static_unwind_result_v1 {
    uint64_t image, control_pc, function_entry, establisher;
    uint64_t handler, handler_data, handler_data_limit;
    uint64_t image_size;
};
_Static_assert(sizeof(struct execute_static_unwind_result_v1)==64, "static unwind ABI");
#endif
