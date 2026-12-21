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

int CDECL _vscprintf(const char *format,va_list args)
{
    return __stdio_common_vsprintf(_CRT_INTERNAL_PRINTF_STANDARD_SNPRINTF_BEHAVIOR,
        NULL,0,format,NULL,args);
}

int CDECL _vsnprintf_s(char *out,size_t size,size_t count,const char *format,va_list args)
{
    return __stdio_common_vsnprintf_s(0,out,size,count,format,NULL,args);
}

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

int CDECL wcrtomb_s(size_t *written,char *dst,size_t count,WCHAR ch,mbstate_t *state)
{
    if (state) *state=(mbstate_t){0};
    if (!dst) {
        if (!MSVCRT_CHECK_PMT(!count)) return EINVAL;
        if (written) *written=1;
        return 0;
    }
    char bytes[MB_LEN_MAX];
    int len;
    int error=_wctomb_s_l(&len,bytes,sizeof(bytes),ch,NULL);
    if (!error) {
        if ((size_t)len>count) { *_errno()=error=ERANGE; len=-1; }
        else memcpy(dst,bytes,len);
    }
    if (written) *written=len;
    /* In a UTF-8 locale UCRT reports an isolated surrogate through
     * errno and the output count, leaving the function result at zero. */
    if (error==EILSEQ && get_locinfo()->lc_codepage==CP_UTF8) return 0;
    return error;
}
