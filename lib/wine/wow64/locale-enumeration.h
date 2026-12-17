/* Wine enumerates immutable NLS data on the native side. Hand the results
 * back to PE32 before calling into the application. This also permits
 * nested enumerations, including callbacks which pump the message queue. */
enum locale_query {
    LOCALE_IDS, LOCALE_NAMES, CALENDAR_IDS, CALENDAR_NAMES, TIME_IDS, TIME_NAMES
};
struct locale_record {
    DWORD bytes, value;
    WCHAR text[];
};
#ifdef _WIN64
struct locale_list {
    BYTE *buffer;
    DWORD size, capacity;
};
static struct thread32 *current_thread32(void)
{
    return *(struct thread32 **)((BYTE *)NtCurrentTeb()+0x1488);
}
static BOOL record_locale(WCHAR *name,DWORD value)
{
    /* The legacy callbacks have no context parameter. */
    struct locale_list *list=current_thread32()->locales;
    DWORD len=lstrlenW(name)+1;
    DWORD bytes=(sizeof(struct locale_record)+len*sizeof(WCHAR)+3)&~3u;
    if (bytes>MAXDWORD-list->size) {
        list->size=MAXDWORD;
        SetLastError(ERROR_ARITHMETIC_OVERFLOW);
        return FALSE;
    }
    if (list->size+bytes<=list->capacity) {
        struct locale_record *record=(void *)(list->buffer+list->size);
        record->bytes=bytes;
        record->value=value;
        for (DWORD i=0;i<len;i++) record->text[i]=name[i];
    }
    list->size+=bytes;
    return TRUE;
}
static BOOL CALLBACK locale_string(WCHAR *name) { return record_locale(name,0); }
static BOOL CALLBACK locale_name(WCHAR *name,DWORD flags,LPARAM param) { return record_locale(name,flags); }
static BOOL CALLBACK time_format(WCHAR *format,LPARAM param) { return record_locale(format,0); }
static BOOL CALLBACK calendar_id(WCHAR *name,CALID id) { return record_locale(name,id); }
static BOOL CALLBACK calendar_name(WCHAR *name,CALID id,WCHAR *reserved,LPARAM param)
{
    return record_locale(name,id);
}
S(GuestLocaleList) {
    struct thread32 *thread=current_thread32();
    struct locale_list list={P(4),0,a[5]};
    thread->locales=&list;
    BOOL ok;
    switch (a[0]) {
    case LOCALE_IDS: ok=EnumSystemLocalesW(locale_string,a[3]); break;
    case LOCALE_NAMES: ok=EnumSystemLocalesEx(locale_name,a[3],0,NULL); break;
    case CALENDAR_IDS: ok=EnumCalendarInfoExW(calendar_id,a[1],a[2],a[3]); break;
    case CALENDAR_NAMES: ok=EnumCalendarInfoExEx(calendar_name,P(1),a[2],NULL,a[3],0); break;
    case TIME_IDS: ok=EnumTimeFormatsW(locale_string,a[1],a[3]); break;
    case TIME_NAMES: ok=EnumTimeFormatsEx(time_format,P(1),a[3],0); break;
    default: SetLastError(ERROR_INVALID_PARAMETER); ok=FALSE; break;
    }
    thread->locales=NULL;
    return ok ? list.size : -1;
}
S(GetCalendarInfoW) { return GetCalendarInfoW(a[0],a[1],a[2],P(3),a[4],P(5)); }
S(GetCalendarInfoEx) { return GetCalendarInfoEx(P(0),a[1],P(2),a[3],P(4),a[5],P(6)); }
S(GetNLSVersionEx) { return GetNLSVersionEx(a[0],P(1),P(2)); }
S(GetDateFormatEx) { return GetDateFormatEx(P(0),a[1],P(2),P(3),P(4),a[5],P(6)); }
S(GetTimeFormatEx) { return GetTimeFormatEx(P(0),a[1],P(2),P(3),P(4),a[5]); }
#else
DWORD WINAPI GuestLocaleList(DWORD,DWORD,DWORD,DWORD,void *,DWORD);

static BOOL enum_nls(enum locale_query kind,DWORD locale,CALID id,DWORD flags,void *callback,
                     BOOL ansi,LPARAM param)
{
    if (!callback) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    DWORD bytes,capacity=kind==LOCALE_NAMES ? 32768 : kind==LOCALE_IDS ? 16384 : 1024;
    BYTE *buffer;
    for (;;) {
        buffer=HeapAlloc(GetProcessHeap(),0,capacity);
        if (!buffer) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
        bytes=GuestLocaleList(kind,locale,id,flags,buffer,capacity);
        if (bytes<=capacity) break;
        DWORD error=GetLastError();
        HeapFree(GetProcessHeap(),0,buffer);
        if (bytes==MAXDWORD) { SetLastError(error); return FALSE; }
        capacity=bytes;
    }
    for (DWORD offset=0;offset<bytes;) {
        struct locale_record *item=(void *)(buffer+offset);
        offset+=item->bytes;
        BOOL more;
        switch (kind) {
        case LOCALE_IDS:
            if (ansi) {
                char text[9];
                for (int j=0;j<9;j++) text[j]=(char)item->text[j];
                more=((LOCALE_ENUMPROCA)callback)(text);
            } else more=((LOCALE_ENUMPROCW)callback)(item->text);
            break;
        case LOCALE_NAMES: more=((LOCALE_ENUMPROCEX)callback)(item->text,item->value,param); break;
        case CALENDAR_IDS: more=((CALINFO_ENUMPROCEXW)callback)(item->text,item->value); break;
        case CALENDAR_NAMES: more=((CALINFO_ENUMPROCEXEX)callback)(item->text,item->value,NULL,param); break;
        case TIME_IDS: more=((TIMEFMT_ENUMPROCW)callback)(item->text); break;
        case TIME_NAMES: more=((TIMEFMT_ENUMPROCEX)callback)(item->text,param); break;
        }
        if (!more) break;
    }
    HeapFree(GetProcessHeap(),0,buffer);
    return TRUE;
}
BOOL WINAPI PortEnumSystemLocalesW(LOCALE_ENUMPROCW proc,DWORD flags)
{
    return enum_nls(LOCALE_IDS,0,0,flags,proc,FALSE,0);
}
BOOL WINAPI PortEnumSystemLocalesA(LOCALE_ENUMPROCA proc,DWORD flags)
{
    return enum_nls(LOCALE_IDS,0,0,flags,proc,TRUE,0);
}
BOOL WINAPI PortEnumSystemLocalesEx(LOCALE_ENUMPROCEX proc,DWORD flags,LPARAM param,void *reserved)
{
    if (reserved) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return enum_nls(LOCALE_NAMES,0,0,flags,proc,FALSE,param);
}
BOOL WINAPI PortEnumCalendarInfoExW(CALINFO_ENUMPROCEXW proc,LCID locale,CALID id,CALTYPE type)
{
    return enum_nls(CALENDAR_IDS,locale,id,type,proc,FALSE,0);
}
BOOL WINAPI PortEnumCalendarInfoExEx(CALINFO_ENUMPROCEXEX proc,LPCWSTR name,CALID id,LPCWSTR reserved,CALTYPE type,LPARAM param)
{
    if (reserved) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return enum_nls(CALENDAR_NAMES,(DWORD)name,id,type,proc,FALSE,param);
}
BOOL WINAPI PortEnumTimeFormatsW(TIMEFMT_ENUMPROCW proc,LCID locale,DWORD flags)
{
    return enum_nls(TIME_IDS,locale,0,flags,proc,FALSE,0);
}
BOOL WINAPI PortEnumTimeFormatsEx(TIMEFMT_ENUMPROCEX proc,LPCWSTR name,DWORD flags,LPARAM param)
{
    return enum_nls(TIME_NAMES,(DWORD)name,0,flags,proc,FALSE,param);
}
#endif
