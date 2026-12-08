/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef EXECUTE_STATIC_UNWIND_H
#define EXECUTE_STATIC_UNWIND_H
/* Private AMD64 exception metadata snapshot. Addresses are guest VAs,
 * metadata bound is a ceiling, and nothing here grants a callback lease. */
struct execute_static_unwind_result_v1 {
    unsigned long long image, control_pc, function_entry, establisher;
    unsigned long long handler, handler_data, handler_data_limit;
    unsigned long long image_size;
};
_Static_assert(sizeof(struct execute_static_unwind_result_v1)==64, "static unwind ABI");
#endif
