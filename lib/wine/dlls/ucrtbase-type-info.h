/* Adapter for the pinned Wine MSVCRT demangler and RTTI name cache.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdarg.h>

typedef void *(CDECL *malloc_func_t)(size_t size);
typedef void (CDECL *free_func_t)(void *ptr);
typedef struct {
    SLIST_ENTRY entry;
    char name[1];
} type_info_entry;

static void rtti_decimal(char *text, BOOL negative, unsigned value)
{
    char digits[10];
    unsigned count = 0;
    if (negative) *text++ = '-';
    do {
        digits[count++] = '0' + value % 10;
        value /= 10;
    } while (value);
    while (count) *text++ = digits[--count];
    *text = '\0';
}

#define _UCRT
#define TRACE_ON(channel) 0
#define assert(condition) ((void)0)
#include "wine-ucrt-type-info.inc"
#undef assert
#undef TRACE_ON
#undef _UCRT
