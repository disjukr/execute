/* Wine calendar formatting in the compact C locale. */
#include <time.h>
#include <sys/timeb.h>
#ifndef TIME_UTC
#define TIME_UTC 1
#endif
#include "wine-ucrt-epoch-time.inc"
#define STRFTIME_CHAR WCHAR
#define STRFTIME_TD(td,name) ((td)->wstr.names.name)
static const int MAX_SECONDS=60;
static inline BOOL IsLeapYear(int year)
{
    return year%4==0 && (year%100!=0 || year%400==0);
}

typedef struct {
    SHORT Year, Month, Day, Hour, Minute, Second, Milliseconds, Weekday;
} TIME_FIELDS;
__declspec(dllimport) void WINAPI RtlTimeToTimeFields(const LARGE_INTEGER *,TIME_FIELDS *);
int CDECL _localtime64_s(struct tm *,const __time64_t *);

static DWORD crt_guest_time_zone(TIME_ZONE_INFORMATION *info)
{
    DYNAMIC_TIME_ZONE_INFORMATION zone;
    DWORD id=GetDynamicTimeZoneInformation(&zone);
    if (id!=TIME_ZONE_ID_INVALID) {
        info->Bias=zone.Bias;
        info->StandardBias=zone.StandardBias;
        info->DaylightBias=zone.DaylightBias;
        memcpy(info->StandardName,zone.StandardName,sizeof(info->StandardName));
        memcpy(info->DaylightName,zone.DaylightName,sizeof(info->DaylightName));
        info->StandardDate=zone.StandardDate;
        info->DaylightDate=zone.DaylightDate;
    }
    return id;
}

static void crt_copy_zone_name(char *dst,const char *src,size_t capacity)
{
    size_t count=min(strlen(src),capacity-1);
    memcpy(dst,src,count);
    dst[count]=0;
}

static char *crt_zone_env(char *out,DWORD capacity)
{
    /* _putenv and _wputenv mirror updates to the process environment. */
    WCHAR wide[128];
    DWORD size=GetEnvironmentVariableW(L"TZ",wide,ARRAY_SIZE(wide));
    if (!size || size>=ARRAY_SIZE(wide) || size>=capacity) return NULL;
    for (DWORD i=0;i<size;++i) {
        if (wide[i]>0x7f) return NULL;
        out[i]=(char)wide[i];
    }
    out[size]=0;
    return out;
}

static long crt_zone_part(const char *value,char **end,long max_value)
{
    long parsed=strtol(value,end,10);
    return parsed<0 ? 0 : min(parsed,max_value);
}

/* Keep the initialization separate from Wine's subsequent field assignments.
   The optimized CRT memset can lower to overlapping vector stores. */
static __attribute__((noinline)) void crt_clear_time_zone(TIME_ZONE_INFORMATION *zone)
{
    *zone=(TIME_ZONE_INFORMATION){0};
}

static CRITICAL_SECTION crt_time_lock={.LockCount=-1};
#define _lock(mode) EnterCriticalSection(&crt_time_lock)
#define _unlock(mode) LeaveCriticalSection(&crt_time_lock)
#include "wine-ucrt-localtime.inc"
#undef _lock
#undef _unlock

int CDECL _localtime64_s(struct tm *result,const __time64_t *seconds)
{
    EnterCriticalSection(&crt_time_lock);
    _tzset_init();
    int error=crt_localtime(result,seconds);
    LeaveCriticalSection(&crt_time_lock);
    return error;
}

static int crt_bounded_wide_printf(WCHAR *buffer,SIZE_T size,const WCHAR *format,...)
{
    va_list args;
    va_start(args,format);
    int result=__stdio_common_vswprintf(_CRT_INTERNAL_PRINTF_STANDARD_SNPRINTF_BEHAVIOR,
                                      buffer,size,format,NULL,args);
    va_end(args);
    return result>=0 && (SIZE_T)result<size ? result : -1;
}
#define _snwprintf crt_bounded_wide_printf
#define _isleadbyte_l(ch,loc) FALSE
#include "wine-ucrt-time.inc"
#undef _isleadbyte_l
#undef _snwprintf

size_t CDECL _Strftime(char *buffer,size_t count,const char *format,
                       const struct tm *value,void *calendar)
{
    if (!MSVCRT_CHECK_PMT(buffer && count && format)) return 0;
    *buffer=0;
    if (count>SIZE_MAX/sizeof(WCHAR)) { *_errno()=ERANGE; return 0; }
    SIZE_T chars=strlen(format)+1;
    WCHAR *wide_format=malloc(chars*sizeof(WCHAR));
    WCHAR *wide_result=malloc(count*sizeof(WCHAR));
    SIZE_T length=0;
    if (wide_format && wide_result) {
        for (SIZE_T i=0;i<chars;++i) wide_format[i]=(BYTE)format[i];
        length=_Wcsftime(wide_result,count,wide_format,value,calendar);
        for (SIZE_T i=0;i<length;++i) {
            if (wide_result[i]>255) { *_errno()=EILSEQ; length=0; break; }
            buffer[i]=(char)wide_result[i];
        }
        buffer[length]=0;
    }
    free(wide_format);
    free(wide_result);
    return length;
}

size_t CDECL strftime(char *buffer,size_t count,const char *format,const struct tm *value)
{
    return _Strftime(buffer,count,format,value,NULL);
}

size_t CDECL crt_strftime_l(char *buffer,size_t count,const char *format,
                           const struct tm *value,_locale_t locale)
{
    return _Strftime(buffer,count,format,value,locale ? locale->locinfo->lc_time_curr : NULL);
}

clock_t CDECL clock(void)
{
    ULONGLONG elapsed=GetTickCount64()-crt_load_time;
    return elapsed>LONG_MAX ? (clock_t)-1 : (clock_t)elapsed;
}
