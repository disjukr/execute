/* Wine's common printf engine backed by guest memory buffers.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <corecrt_stdio_config.h>
#include <stdarg.h>

#define FIXME(...) ((void)0)
#define signbit(value) __builtin_signbit(value)
#define isnan(value) __builtin_isnan(value)
#define isinf(value) __builtin_isinf(value)
#define _ARGMAX 100
#define _wctomb_s_l crt_wctomb_s_l
#define _wctomb_l crt_wctomb_l
#define _mbtowc_l crt_mbtowc_l

/* Argument tags and counted-string layout used by Wine's formatter. */
enum { VT_I8 = 20, VT_INT = 22, VT_R8 = 5, VT_PTR = 26 };
typedef struct {
    USHORT Length, MaximumLength;
    WCHAR *Buffer;
} UNICODE_STRING;

static BOOL n_format_enabled;

#include "wine-ucrt-printf-convert.inc"
#include "wine-ucrt-printf-data.inc"
#include "wine-ucrt-printf.h"
#define PRINTF_WIDE
#include "wine-ucrt-printf.h"
#undef PRINTF_WIDE
#include "wine-ucrt-printf-functions.inc"

int CDECL _vscwprintf(const WCHAR *format,va_list args)
{
    return __stdio_common_vswprintf(_CRT_INTERNAL_PRINTF_LEGACY_WIDE_SPECIFIERS,
        NULL,0,format,NULL,args);
}

int CDECL _vsnwprintf_s(WCHAR *out,size_t size,size_t count,const WCHAR *format,va_list args)
{
    return __stdio_common_vsnwprintf_s(_CRT_INTERNAL_PRINTF_LEGACY_WIDE_SPECIFIERS,
        out,size,count,format,NULL,args);
}

int CDECL mbtowc(WCHAR *dst,const char *src,size_t count)
{
    return _mbtowc_l(dst,src,count,NULL);
}
