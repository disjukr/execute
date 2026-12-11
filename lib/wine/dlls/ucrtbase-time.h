/* Wine calendar formatting in the compact C locale. */
#include <time.h>
#include "wine-ucrt-epoch-time.inc"
#define STRFTIME_CHAR WCHAR
#define STRFTIME_TD(td,name) ((td)->wstr.names.name)
static const int MAX_SECONDS=60;
static inline BOOL IsLeapYear(int year)
{
    return year%4==0 && (year%100!=0 || year%400==0);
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
