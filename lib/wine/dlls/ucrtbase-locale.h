/* Wine's initial C locale, adapted to the guest's FLS and NLS imports.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <ctype.h>
#include <locale.h>

/* UCRT's mbstate_t layout for the two public conversion APIs. */
typedef struct {
    ULONG character;
    USHORT byte, state;
} mbstate_t;

#undef isalpha
#undef isalnum
#undef isupper
#undef islower
#undef isdigit
#undef isspace
#undef isxdigit
#undef iswascii
#undef iswcntrl
#undef iswpunct
#undef _iswcntrl_l
#undef _iswpunct_l
#define _iswcntrl_l crt_iswcntrl_l
#define _iswpunct_l crt_iswpunct_l
#undef iswctype
#undef iswupper
#undef iswdigit
#undef iswalpha
#undef iswspace
#undef iswalnum
#undef iswxdigit
#undef tolower
#undef toupper
#undef __isascii
#undef _isspace_l
#undef _iswdigit_l
#undef _iswalpha_l
#undef _iswspace_l
#undef _iswupper_l
#define _isctype_l crt_isctype_l
#define _isspace_l crt_isspace_l
#define _iswctype_l crt_iswctype_l
#define _iswalpha_l crt_iswalpha_l
#define _iswdigit_l crt_iswdigit_l
#define _iswspace_l crt_iswspace_l
#define _iswupper_l crt_iswupper_l
#define _tolower_l crt_tolower_l
#define _memicmp_l crt_memicmp_l
#define _mbscmp_l crt_mbscmp_l
#define _mbstrlen_l crt_mbstrlen_l
#define _towlower_l crt_towlower_l
#define _towupper_l crt_towupper_l
#define _wcsicmp_l crt_wcsicmp_l
#define _wcslwr_s_l crt_wcslwr_s_l
#define _wcsupr_s_l crt_wcsupr_s_l
#define _wcsupr_l crt_wcsupr_l
#define _strnicmp_l crt_strnicmp_l
#define _strtoi64_l crt_strtoi64_l
#define _strtoui64_l crt_strtoui64_l
#define _strtol_l crt_strtol_l
#define _strtoul_l crt_strtoul_l
#define _wcstoi64_l crt_wcstoi64_l
#define _wtoi64_l crt_wtoi64_l
#define _wcstol_l crt_wcstol_l
#define _wcstoui64_l crt_wcstoui64_l
#define _wcstoul_l crt_wcstoul_l
#define _wcstod_l crt_wcstod_l
#define _wcstof_l crt_wcstof_l
#define _wtol_l crt_wtol_l
#define _wtoi_l crt_wtoi_l
#define _wcsnicmp_l crt_wcsnicmp_l
#define _strtod_l crt_strtod_l
#define _strtof_l crt_strtof_l
#define _atol_l crt_atol_l
#define _atoi_l crt_atoi_l
#define _mbstowcs_l crt_mbstowcs_l
#define _mbstowcs_s_l crt_mbstowcs_s_l
#define _locale_t execute_crt_locale
#define pthreadlocinfo execute_crt_locinfo_ptr
#define I64_MAX INT64_MAX
#define I64_MIN INT64_MIN
#define UI64_MAX UINT64_MAX
#define DBL80_MAX_10_EXP 4932
#define DBL80_MIN_10_EXP (-4951)
#define LOCALE_THREAD 0x2

static char empty[] = "";
#include "wine-ucrt-locale-data.inc"

typedef struct {
    unsigned short *pctype;
    struct lconv *lconv;
    unsigned int lc_codepage;
    unsigned int lc_collate_cp;
    unsigned int mb_cur_max;
    WCHAR *lc_name[LC_MAX+1];
    __lc_time_data *lc_time_curr;
} execute_crt_locinfo;
typedef execute_crt_locinfo *execute_crt_locinfo_ptr;

typedef struct {
    pthreadlocinfo locinfo;
} *execute_crt_locale;

static LONG global_utf8_locale;
static BOOL using_utf8_locale(void)
{
    thread_data_t *data=msvcrt_get_thread_data();
    return (data->locale_flags & LOCALE_THREAD) ? data->utf8_locale :
        InterlockedCompareExchange(&global_utf8_locale,0,0);
}

static pthreadlocinfo get_locinfo(void)
{
    static execute_crt_locinfo c_locale = {
        .pctype = MSVCRT__ctype + 1,
        .lconv = &cloc_lconv,
        .mb_cur_max = 1,
        .lc_time_curr = &cloc_time_data,
    };
    /* The bundled English time and decimal tables are also used for
     * the guest's UTF-8 English locale. Keep its NLS identity separate. */
    static WCHAR english[]=L"en-US";
    static execute_crt_locinfo utf8_locale = {
        .pctype = MSVCRT__ctype + 1,
        .lconv = &cloc_lconv,
        .lc_codepage = CP_UTF8,
        .lc_collate_cp = CP_UTF8,
        .mb_cur_max = 4,
        .lc_name = {NULL,english,english,english,english,english},
        .lc_time_curr = &cloc_time_data,
    };
    return using_utf8_locale() ? &utf8_locale : &c_locale;
}

/* Wine's _ismbblead_l uses the low byte and the lead-byte ranges from
 * GetCPInfo. Use the guest's ANSI code page until a UTF-8 locale is selected. */
int CDECL _ismbblead(unsigned c)
{
    return !using_utf8_locale() && IsDBCSLeadByte((BYTE)c);
}

static int _tolower_l(int c, execute_crt_locale locale)
{
    return tolower(c);
}

static WORD *const MSVCRT__pwctype = MSVCRT__wctype + 1;

/* Keep Wine's numeric parser's internal assertions without a host CRT import. */
#define assert(condition) do { if (!(condition)) __builtin_trap(); } while (0)
#include "wine-ucrt-bnum.h"
#undef assert
static CRITICAL_SECTION crt_locale_lock={.LockCount=-1};
#define _lock(mode) EnterCriticalSection(&crt_locale_lock)
#define _unlock(mode) LeaveCriticalSection(&crt_locale_lock)
#define EOF (-1)
float CDECL roundf(float);
double CDECL round(double);
double CDECL rint(double);
#define MAX_LOCALE_LENGTH 256
#include "wine-ucrt-locale.inc"
#undef EOF
#undef _lock
#undef _unlock

int CDECL atoi(const char *string)
{
    return _atoi_l(string,NULL);
}

char *CDECL setlocale(int category,const char *locale)
{
    static char c_name[]="C";
    if (category<LC_MIN || category>LC_MAX) return NULL;
    static char utf8_name[]="en-US.UTF8";
    if (!locale) return using_utf8_locale() ? utf8_name : c_name;
    BOOL utf8=!(locale[0]=='C' && !locale[1]);
    if (utf8 && *locale && _stricmp(locale,"en-US.UTF8") && _stricmp(locale,"en-US.UTF-8") &&
        _stricmp(locale,".UTF8") && _stricmp(locale,".UTF-8")) return NULL;
    if (category!=LC_ALL && utf8!=using_utf8_locale()) return NULL;
    thread_data_t *data=msvcrt_get_thread_data();
    if (data->locale_flags & LOCALE_THREAD) data->utf8_locale=utf8;
    else InterlockedExchange(&global_utf8_locale,utf8);
    return utf8 ? utf8_name : c_name;
}
