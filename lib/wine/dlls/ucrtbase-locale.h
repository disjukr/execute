/* Wine's initial C locale, adapted to the guest's FLS and NLS imports.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <ctype.h>
#include <locale.h>

#undef isalpha
#undef isalnum
#undef isupper
#undef islower
#undef isdigit
#undef isspace
#undef isxdigit
#undef iswascii
#undef iswctype
#undef iswalnum
#undef iswalpha
#undef iswblank
#undef iswcntrl
#undef iswdigit
#undef iswgraph
#undef iswlower
#undef iswprint
#undef iswpunct
#undef iswspace
#undef iswupper
#undef iswxdigit
#undef tolower
#undef toupper
#undef __isascii
#undef _isspace_l
#undef _iswctype_l
#undef _iswalnum_l
#undef _iswalpha_l
#undef _iswblank_l
#undef _iswcntrl_l
#undef _iswdigit_l
#undef _iswgraph_l
#undef _iswlower_l
#undef _iswprint_l
#undef _iswpunct_l
#undef _iswspace_l
#undef _iswupper_l
#undef _iswxdigit_l
#define _isctype_l crt_isctype_l
#define _isspace_l crt_isspace_l
#define _iswctype_l crt_iswctype_l
#define _iswalnum_l crt_iswalnum_l
#define _iswalpha_l crt_iswalpha_l
#define _iswblank_l crt_iswblank_l
#define _iswcntrl_l crt_iswcntrl_l
#define _iswdigit_l crt_iswdigit_l
#define _iswgraph_l crt_iswgraph_l
#define _iswlower_l crt_iswlower_l
#define _iswprint_l crt_iswprint_l
#define _iswpunct_l crt_iswpunct_l
#define _iswspace_l crt_iswspace_l
#define _iswupper_l crt_iswupper_l
#define _iswxdigit_l crt_iswxdigit_l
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
#define _stricmp_l crt_stricmp_l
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
#define _strcoll_l crt_strcoll_l
#define _wcscoll_l crt_wcscoll_l
#define _strxfrm_l crt_strxfrm_l
#define _wcsxfrm_l crt_wcsxfrm_l
#define _mbstowcs_s_l crt_mbstowcs_s_l
#define _locale_t execute_crt_locale
#define pthreadlocinfo execute_crt_locinfo_ptr
#define I64_MAX INT64_MAX
#define I64_MIN INT64_MIN
#define UI64_MAX UINT64_MAX
#define DBL80_MAX_10_EXP 4932
#define DBL80_MIN_10_EXP (-4951)

static char empty[] = "";
#include "wine-ucrt-locale-data.inc"

typedef struct {
    unsigned short *pctype;
    struct lconv *lconv;
    unsigned int lc_codepage;
    unsigned int lc_collate_cp;
    unsigned int mb_cur_max;
    WCHAR *lc_name[LC_MAX+1];
    LCID lc_handle[LC_MAX+1];
    __lc_time_data *lc_time_curr;
} execute_crt_locinfo;
typedef execute_crt_locinfo *execute_crt_locinfo_ptr;

typedef struct crt_locale_handle {
    pthreadlocinfo locinfo;
} *execute_crt_locale;

#include "crt-locale-selection.h"

static pthreadlocinfo crt_locale_table(BOOL utf8)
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
        .lc_handle = {
            [LC_CTYPE]=MAKELCID(MAKELANGID(LANG_ENGLISH,SUBLANG_ENGLISH_US),SORT_DEFAULT),
            [LC_COLLATE]=MAKELCID(MAKELANGID(LANG_ENGLISH,SUBLANG_ENGLISH_US),SORT_DEFAULT),
        },
        .lc_time_curr = &cloc_time_data,
    };
    return utf8 ? &utf8_locale : &c_locale;
}

static pthreadlocinfo get_locinfo(void)
{
    return crt_locale_table(using_utf8_locale());
}

#ifdef _WIN64
/* The exposed CRT locale contains a private descriptor. Its tables are
 * shared with setlocale and remain valid if the thread changes its locale. */
struct owned_locale {
    struct crt_locale_handle handle;
    execute_crt_locinfo info;
};

static execute_crt_locale make_locale(int category,BOOL utf8)
{
    struct owned_locale *obj=malloc(sizeof(*obj));
    if (!obj) return NULL;
    pthreadlocinfo table=crt_locale_table(utf8);
    obj->handle.locinfo=&obj->info;
    obj->info=*crt_locale_table(category==LC_ALL && utf8);
    if (category!=LC_ALL) {
        obj->info.lc_name[category]=table->lc_name[category];
        obj->info.lc_handle[category]=table->lc_handle[category];
        if (category==LC_CTYPE) {
            obj->info.lc_codepage=table->lc_codepage;
            obj->info.mb_cur_max=table->mb_cur_max;
        }
        if (category==LC_COLLATE) obj->info.lc_collate_cp=table->lc_collate_cp;
    }
    return &obj->handle;
}

execute_crt_locale CDECL crt_create_locale(int category,const char *name)
{
    if (!name || category<LC_MIN || category>LC_MAX) return NULL;
    BOOL utf8=!(name[0]=='C' && !name[1]);
    if (utf8 && *name && _stricmp(name,"en-US.UTF8") && _stricmp(name,"en-US.UTF-8") &&
        _stricmp(name,".UTF8") && _stricmp(name,".UTF-8")) return NULL;
    return make_locale(category,utf8);
}

execute_crt_locale CDECL crt_wcreate_locale(int category,const WCHAR *name)
{
    if (!name) return NULL;
    int n=WideCharToMultiByte(CP_UTF8,0,name,-1,NULL,0,NULL,NULL);
    if (!n) return NULL;
    char *utf8=malloc(n);
    if (!utf8) return NULL;
    execute_crt_locale obj=NULL;
    if (WideCharToMultiByte(CP_UTF8,0,name,-1,utf8,n,NULL,NULL))
        obj=crt_create_locale(category,utf8);
    free(utf8);
    return obj;
}

execute_crt_locale CDECL crt_get_current_locale(void)
{
    return make_locale(LC_ALL,using_utf8_locale());
}

void CDECL crt_free_locale(execute_crt_locale locale)
{
    free(locale);
}
#endif

/* Wine's _ismbblead_l uses the low byte and the lead-byte ranges from
 * GetCPInfo. Use the guest's ANSI code page until a UTF-8 locale is selected. */
int CDECL _ismbblead(unsigned c)
{
    return !using_utf8_locale() && IsDBCSLeadByte((BYTE)c);
}

/* The supported C and en-US.UTF8 locales share their single-byte case
 * mappings. High UTF-8 bytes do not denote individual characters. */
int CDECL crt_tolower_l(int c, execute_crt_locale locale)
{
    return tolower(c);
}

int CDECL crt_toupper_l(int c, execute_crt_locale locale)
{
    return toupper(c);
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
typedef crt_mbstate mbstate_t;
#ifdef _WIN64
#include "ucrtbase-convert.h"
#include "wine-ucrt-locale.inc"
#include "ucrtbase-collate.h"
#else
#include "wine-msvcrt32-locale.inc"
#endif
#undef EOF
#undef _lock
#undef _unlock

int CDECL atoi(const char *string)
{
    return _atoi_l(string,NULL);
}
