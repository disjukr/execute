/* Adapters for Wine's locale-data queries over the compact AMD64 guest. */
#define _KERNEL32_
#define __WINESRC__
#define __fastfail execute_kernelbase_locale_header_fastfail
#include "windef.h"
#include "winbase.h"
#include "winerror.h"
#include "winnls.h"
#include "winreg.h"
#include "winternl.h"
#undef __fastfail
#include <limits.h>
#include <stdarg.h>
#include "../../process/layout.h"
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
#include "../../process/bulk.h"

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)

extern const BYTE execute_locale_table[];
extern const BYTE execute_geo_table[];
#include "wine-kernelbase-locale-data.inc"
_Static_assert(EXECUTE_LOCALE_DATA_LCID==EXECUTE_DEFAULT_LCID,"guest default locale catalog");
static const NLS_LOCALE_HEADER *const locale_table = (const void *)execute_locale_table;
static const NLS_LOCALE_LCID_INDEX *const lcids_index = (const void *)(execute_locale_table+EXECUTE_LCID_OFFSET);
static const NLS_LOCALE_LCNAME_INDEX *const lcnames_index = (const void *)(execute_locale_table+EXECUTE_LCNAME_OFFSET);
static const WCHAR *const locale_strings = (const void *)(execute_locale_table+EXECUTE_LOCALE_STRINGS_OFFSET);
static const NLS_LOCALE_DATA *guest_default_locale(LCID lcid);
#define user_lcid ((LCID)EXECUTE_USER_LCID)
#define system_lcid ((LCID)EXECUTE_SYSTEM_LCID)
#define user_ui_lcid ((LCID)EXECUTE_UI_LANGID)
#define user_locale guest_default_locale(user_lcid)
#define system_locale guest_default_locale(system_lcid)
#define user_ui_locale guest_default_locale(user_ui_lcid)

static void locale_copy(void *destination,const void *source,SIZE_T count)
{
    if (count>=256 && bulk_memory(BULK_MOVE,destination,(uintptr_t)source,count)) return;
    BYTE *out=destination;
    const BYTE *in=source;
    while (count--) *out++=*in++;
}

static void locale_move(void *destination,const void *source,SIZE_T count)
{
    if (count>=256 && bulk_memory(BULK_MOVE,destination,(uintptr_t)source,count)) return;
    BYTE *out=destination;
    const BYTE *in=source;
    if ((ULONG_PTR)out<=(ULONG_PTR)in) locale_copy(out,in,count);
    else while (count) { --count; out[count]=in[count]; }
}

static int locale_mem_compare(const void *first,const void *second,SIZE_T count)
{
    const BYTE *left=first,*right=second;
    for (SIZE_T i=0;i<count;++i) if (left[i]!=right[i]) return left[i]-right[i];
    return 0;
}

static void locale_clear(void *destination,int value,SIZE_T count)
{
    BYTE *out=destination;
    if (count>=512 && bulk_memory(BULK_SET,destination,(BYTE)value,count)) return;
    while (count--) *out++=(BYTE)value;
}

__declspec(dllimport) int __cdecl _vsnwprintf(WCHAR *,size_t,const WCHAR *,va_list);
static int locale_printf(WCHAR *output,size_t capacity,const WCHAR *format,...)
{
    va_list args;
    va_start(args,format);
    int result=_vsnwprintf(output,capacity,format,args);
    va_end(args);
    return result>=0 && (size_t)result<capacity ? result : -1;
}

static WCHAR *locale_copy_limit(WCHAR *out,const WCHAR *source,int capacity)
{
    if (capacity>0) {
        int i=0;
        while (i<capacity-1 && source[i]) {out[i]=source[i]; ++i;}
        out[i]=0;
    }
    return out;
}

static int locale_reg_signed(const WCHAR *text,WCHAR **end,int base)
{
    /* Wine parses International's numeric REG_SZ values as decimal. */
    const WCHAR *original=text;
    while (*text==L' ' || (*text>=L'\t' && *text<=L'\r')) ++text;
    BOOL negative=*text==L'-';
    if (negative || *text==L'+') ++text;
    const WCHAR *start=text;
    unsigned int value=0;
    unsigned int max_value=(unsigned int)INT_MAX+negative;
    while (*text>=L'0' && *text<=L'9') {
        unsigned int digit=*text-L'0';
        if (value>(max_value-digit)/10) value=max_value;
        else value=value*10+digit;
        ++text;
    }
    if (text==start) text=original;
    *end=(WCHAR *)text;
    return negative ? (int)(0u-value) : value;
}

static WCHAR *locale_format_buffer(const WCHAR *format,SIZE_T *capacity)
{
    SIZE_T length=0;
    while (format[length]) ++length;
    /* Each pattern element expands to a bounded locale field. Registry
     * overrides are at most 80 characters and calendar fields fit MAX_PATH. */
    if (length>=INT_MAX/MAX_PATH) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    *capacity=(length+1)*MAX_PATH;
    WCHAR *result=HeapAlloc(GetProcessHeap(),0,*capacity*sizeof(WCHAR));
    if (!result) SetLastError(ERROR_OUTOFMEMORY);
    return result;
}

/* Wine formats the digits backwards and may put the sign and symbol on
 * either side. Reserve room for a separator after every input digit and
 * the (up to four character) negative sign, spaces and parentheses. */
static WCHAR *locale_number_buffer(SIZE_T length, SIZE_T digits, SIZE_T decimal,
                                    SIZE_T separator, SIZE_T symbol, WCHAR **end)
{
    if (length>INT_MAX || digits>INT_MAX || decimal>INT_MAX || separator>INT_MAX || symbol>INT_MAX)
        goto overflow;
    const SIZE_T margin=symbol+8;
    const SIZE_T capacity=(length+1)*(separator+1)+decimal+digits+2*margin+1;
    if (capacity>INT_MAX) goto overflow;
    WCHAR *buffer=HeapAlloc(GetProcessHeap(),0,capacity*sizeof(WCHAR));
    if (!buffer) {
        SetLastError(ERROR_OUTOFMEMORY);
        return NULL;
    }
    *end=buffer+capacity-margin;
    return buffer;
overflow:
    SetLastError(ERROR_INVALID_PARAMETER);
    return NULL;
}

#include "wine-kernelbase-locale-functions.inc"

static const NLS_LOCALE_DATA *guest_default_locale(LCID lcid)
{
    const NLS_LOCALE_LCID_INDEX *entry = find_lcid_entry(lcid);
    if (entry) return get_locale_data(entry->idx);
    return (const void *)(execute_locale_table + EXECUTE_DEFAULT_LOCALE_OFFSET);
}

#include "wine-kernelbase-geo.inc"
static int locale_ansi_length(const char *text)
{
    int length=0;
    while (text[length]) ++length;
    return length;
}

static size_t locale_bounded_length(const WCHAR *text,size_t limit)
{
    size_t length=0;
    while (length<limit && text[length]) ++length;
    return length;
}

/* Wine releases eight optional buffers per sort key. Most short strings
 * fit on the stack, so avoid up to sixteen guest transitions per compare. */
static inline BOOLEAN free_sort_buffer(HANDLE heap,ULONG flags,void *buffer)
{
    return !buffer || RtlFreeHeap(heap,flags,buffer);
}
#define RtlFreeHeap free_sort_buffer
#include "wine-kernelbase-sort-functions.inc"
#undef RtlFreeHeap
#include "kernelbase-preferred-ui.h"

BOOL kernelbase_mui_locale_name(LANGID language,WCHAR *name,INT capacity)
{
    if (PRIMARYLANGID(language)==LANG_NEUTRAL) {
        const struct thread_languages *thread=thread_languages();
        RtlAcquireSRWLockShared(&preferred_ui_lock);
        const NLS_LOCALE_DATA *locale=thread && thread->count ?
            get_locale_data(thread->locales[0]) : preferred_ui_count ?
            get_locale_data(preferred_ui[0]) : user_ui_locale;
        RtlReleaseSRWLockShared(&preferred_ui_lock);
        const WCHAR *locale_name=locale_strings+locale->sname;
        if (capacity<=*locale_name) return FALSE;
        locale_copy(name,locale_name+1,(*locale_name+1)*sizeof(*name));
        return *locale_name!=0;
    }
    LCID lcid=MAKELCID(language,SORT_DEFAULT);
    return GetLocaleInfoW(lcid,LOCALE_SNAME,name,capacity)>1;
}
