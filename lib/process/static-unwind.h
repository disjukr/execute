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
enum execute_static_search_action_v1 {
    EXECUTE_STATIC_SEARCH_HANDLER=1,
    EXECUTE_STATIC_SEARCH_EXHAUSTED=2,
};
/* One safe handler candidate or proof of reaching the active guest entry.
 * This is not a disposition, callback permission, or exception outcome. */
struct execute_static_search_result_v1 {
    unsigned action, frames;
    struct execute_static_unwind_result_v1 frame;
};
_Static_assert(sizeof(struct execute_static_search_result_v1)==72, "static search ABI");
#endif
