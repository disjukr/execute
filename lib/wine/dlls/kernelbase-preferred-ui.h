/* UI language parsing and ordered de-duplication adapted from Wine ntdll/locale.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define MAX_PREFERRED_LANGUAGES 5
#define MAX_MERGED_UI_LANGUAGES (MAX_PREFERRED_LANGUAGES * 16)
static SRWLOCK preferred_ui_lock=SRWLOCK_INIT;
static USHORT preferred_ui[MAX_PREFERRED_LANGUAGES];
static ULONG preferred_ui_count;

static void append_preferred_locale(USHORT *locales,ULONG *count,ULONG capacity,USHORT index)
{
    if (*count==capacity) return;
    for (ULONG i=0;i<*count;++i) if (locales[i]==index) return;
    locales[(*count)++]=index;
}

static BOOL preferred_language_flags(DWORD flags,DWORD extra)
{
    if ((flags & ~(MUI_LANGUAGE_ID|MUI_LANGUAGE_NAME|extra)) ||
        (flags & (MUI_LANGUAGE_ID|MUI_LANGUAGE_NAME))==(MUI_LANGUAGE_ID|MUI_LANGUAGE_NAME)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return TRUE;
}

static void parse_preferred_languages(USHORT *locales,ULONG *count,LPCWSTR list,DWORD flags)
{
    while (list && *list && *count<MAX_PREFERRED_LANGUAGES) {
        SIZE_T length=locale_wide_length(list);
        if (flags&MUI_LANGUAGE_ID) {
            LCID id=0;
            if (length==4) for (SIZE_T i=0;i<length;++i) {
                WCHAR ch=list[i]|0x20;
                if (ch>=L'0' && ch<=L'9') id=(id<<4)+(ch-L'0');
                else if (ch>=L'a' && ch<=L'f') id=(id<<4)+(ch-L'a'+10);
                else { id=0; break; }
            }
            const NLS_LOCALE_LCID_INDEX *entry=id ? find_lcid_entry(id) : NULL;
            if (entry) append_preferred_locale(locales,count,MAX_PREFERRED_LANGUAGES,entry->idx);
        } else if (length<LOCALE_NAME_MAX_LENGTH) {
            const NLS_LOCALE_LCNAME_INDEX *entry=find_lcname_entry(list);
            if (entry) append_preferred_locale(locales,count,MAX_PREFERRED_LANGUAGES,entry->idx);
        }
        list+=length+1;
    }
}

/* Wine stores this list on the TEB. Use a guest FLS slot so the
 * allocation is reclaimed by the same thread teardown as the CRT. */
struct thread_languages {
    ULONG count;
    USHORT locales[MAX_PREFERRED_LANGUAGES];
};
static LONG language_slot=-1;

static void CALLBACK free_thread_languages(void *value)
{
    if (value) HeapFree(GetProcessHeap(),0,value);
}

static struct thread_languages *thread_languages(void)
{
    LONG slot=InterlockedCompareExchange(&language_slot,-1,-1);
    void *data=NULL;
    return slot!=-1 && !RtlFlsGetValue(slot,&data) ? data : NULL;
}

BOOL WINAPI SetThreadPreferredUILanguages(DWORD flags,LPCWSTR list,ULONG *count)
{
    if (!preferred_language_flags(flags,MUI_CONSOLE_FILTER|MUI_COMPLEX_SCRIPT_FILTER|
            MUI_RESET_FILTERS)) return FALSE;
    USHORT locales[MAX_PREFERRED_LANGUAGES];
    ULONG length=0;
    parse_preferred_languages(locales,&length,list,flags);
    if (!length && list && *list) {
        SetLastError(ERROR_GEN_FAILURE);
        return FALSE;
    }
    struct thread_languages *current=thread_languages();
    if (!current && !length) return TRUE;
    if (!current) {
        ULONG slot;
        RtlAcquireSRWLockExclusive(&preferred_ui_lock);
        if (language_slot==-1 && !RtlFlsAlloc(free_thread_languages,&slot))
            InterlockedExchange(&language_slot,slot);
        slot=language_slot;
        RtlReleaseSRWLockExclusive(&preferred_ui_lock);
        if (slot==~0u || !(current=HeapAlloc(GetProcessHeap(),0,sizeof(*current))) ||
            RtlFlsSetValue(slot,current)) {
            free_thread_languages(current);
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return FALSE;
        }
    }
    locale_copy(current->locales,locales,length*sizeof(*locales));
    current->count=length;
    if (length && count) *count=length;
    return TRUE;
}

BOOL WINAPI SetProcessPreferredUILanguages(DWORD flags,LPCWSTR list,ULONG *count)
{
    if (!preferred_language_flags(flags,0)) return FALSE;
    USHORT locales[MAX_PREFERRED_LANGUAGES];
    ULONG length=0;
    parse_preferred_languages(locales,&length,list,flags);
    if (!length && list && *list) {
        SetLastError(ERROR_GEN_FAILURE); /* Wine returns STATUS_UNSUCCESSFUL. */
        return FALSE;
    }
    RtlAcquireSRWLockExclusive(&preferred_ui_lock);
    locale_copy(preferred_ui,locales,length*sizeof(*locales));
    preferred_ui_count=length;
    RtlReleaseSRWLockExclusive(&preferred_ui_lock);
    if (length && count) *count=length;
    return TRUE;
}

static BOOL format_preferred_languages(DWORD flags,const USHORT *locales,ULONG length,
                                       ULONG *count,WCHAR *buffer,ULONG *size)
{
    if (!size || (*size && !buffer)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    ULONG required=length ? 1 : 2;
    for (ULONG i=0;i<length;++i) {
        const NLS_LOCALE_DATA *locale=get_locale_data(locales[i]);
        required+=(flags&MUI_LANGUAGE_ID) ? 5 : locale_strings[locale->sname]+1;
    }
    ULONG capacity=*size;
    *size=required;
    if (buffer && capacity<required) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    if (buffer) {
        if (!length) *buffer++=0;
        for (ULONG i=0;i<length;++i) {
            const NLS_LOCALE_DATA *locale=get_locale_data(locales[i]);
            if (flags&MUI_LANGUAGE_ID) {
                const WCHAR digits[]=L"0123456789ABCDEF";
                for (int shift=12;shift>=0;shift-=4) *buffer++=digits[(locale->ilanguage>>shift)&15];
                *buffer++=0;
            } else {
                const WCHAR *name=locale_strings+locale->sname;
                locale_copy(buffer,name+1,(*name+1)*sizeof(*name));
                buffer+=*name+1;
            }
        }
        *buffer=0;
    }
    if (count) *count=length;
    return TRUE;
}

BOOL WINAPI GetProcessPreferredUILanguages(DWORD flags,ULONG *count,WCHAR *buffer,ULONG *size)
{
    if (!preferred_language_flags(flags,0)) return FALSE;
    USHORT locales[MAX_PREFERRED_LANGUAGES];
    RtlAcquireSRWLockShared(&preferred_ui_lock);
    ULONG length=preferred_ui_count;
    locale_copy(locales,preferred_ui,length*sizeof(*locales));
    RtlReleaseSRWLockShared(&preferred_ui_lock);
    return format_preferred_languages(flags,locales,length,count,buffer,size);
}

static ULONG read_registry_preferred_languages(const WCHAR *key,const WCHAR *value,USHORT *locales)
{
    WCHAR list[MAX_PREFERRED_LANGUAGES*LOCALE_NAME_MAX_LENGTH+1];
    DWORD bytes=sizeof(list);
    ULONG length=0;
    if (!execute_RegGetValueW(HKEY_CURRENT_USER,key,value,
                              RRF_RT_REG_MULTI_SZ,NULL,list,&bytes) &&
        bytes>=2*sizeof(WCHAR) && bytes<=sizeof(list) && !(bytes%sizeof(WCHAR))) {
        ULONG units=bytes/sizeof(WCHAR);
        if (!list[units-1] && !list[units-2]) parse_preferred_languages(locales,&length,list,MUI_LANGUAGE_NAME);
    }
    return length;
}

static ULONG read_user_preferred_languages(USHORT *locales,BOOL include_default)
{
    ULONG length=read_registry_preferred_languages(L"Control Panel\\Desktop",L"PreferredUILanguages",locales);
    if (include_default)
    {
        const NLS_LOCALE_LCID_INDEX *entry=find_lcid_entry(user_ui_lcid);
        if (entry) append_preferred_locale(locales,&length,MAX_PREFERRED_LANGUAGES+1,entry->idx);
    }
    return length;
}

static ULONG read_system_preferred_languages(USHORT *locales,BOOL include_default)
{
    ULONG length=read_registry_preferred_languages(L"Control Panel\\Desktop\\MuiCached",
                                                  L"MachinePreferredUILanguages",locales);
    if (include_default) {
        const NLS_LOCALE_LCID_INDEX *entry=find_lcid_entry(EXECUTE_UI_LANGID);
        if (entry) append_preferred_locale(locales,&length,MAX_PREFERRED_LANGUAGES+1,entry->idx);
    }
    return length;
}

BOOL WINAPI GetSystemPreferredUILanguages(DWORD flags,ULONG *count,WCHAR *buffer,ULONG *size)
{
    if (!preferred_language_flags(flags,MUI_MACHINE_LANGUAGE_SETTINGS)) return FALSE;
    USHORT locales[MAX_PREFERRED_LANGUAGES+1];
    ULONG length=read_system_preferred_languages(locales,TRUE);
    return format_preferred_languages(flags,locales,length,count,buffer,size);
}

BOOL WINAPI GetUserPreferredUILanguages(DWORD flags,ULONG *count,WCHAR *buffer,ULONG *size)
{
    if (!preferred_language_flags(flags,MUI_MACHINE_LANGUAGE_SETTINGS)) return FALSE;
    USHORT locales[MAX_PREFERRED_LANGUAGES+1];
    ULONG length=read_user_preferred_languages(locales,TRUE);
    return format_preferred_languages(flags,locales,length,count,buffer,size);
}

LANGID WINAPI GetThreadUILanguage(void)
{
    const struct thread_languages *thread=thread_languages();
    if (thread && thread->count) return get_locale_data(thread->locales[0])->ilanguage;
    RtlAcquireSRWLockShared(&preferred_ui_lock);
    ULONG length=preferred_ui_count;
    USHORT locale=length ? preferred_ui[0] : 0;
    RtlReleaseSRWLockShared(&preferred_ui_lock);
    if (length) return get_locale_data(locale)->ilanguage;

    USHORT user[MAX_PREFERRED_LANGUAGES+1];
    length=read_user_preferred_languages(user,TRUE);
    return length ? get_locale_data(user[0])->ilanguage : GetSystemDefaultUILanguage();
}

static void append_thread_ui_languages(USHORT *merged,ULONG *merged_count,
                                       const USHORT *locales,ULONG count,BOOL neutral)
{
    /* Wine follows each locale's parent chain and keeps the first occurrence. */
    for (ULONG i=0;i<count;++i)
    {
        USHORT index=locales[i];
        append_preferred_locale(merged,merged_count,MAX_MERGED_UI_LANGUAGES,index);
        if (!neutral) continue;
        const WCHAR *parent=locale_strings+get_locale_data(index)->sparent;
        while (*parent)
        {
            const NLS_LOCALE_LCNAME_INDEX *entry=find_lcname_entry(parent+1);
            if (!entry) break;
            append_preferred_locale(merged,merged_count,MAX_MERGED_UI_LANGUAGES,entry->idx);
            parent=locale_strings+get_locale_data(entry->idx)->sparent;
        }
    }
}

BOOL WINAPI GetThreadPreferredUILanguages(DWORD flags,ULONG *count,WCHAR *buffer,ULONG *size)
{
    const DWORD merge_mask=MUI_UI_FALLBACK|MUI_THREAD_LANGUAGES;
    if (!preferred_language_flags(flags,merge_mask|MUI_CONSOLE_FILTER|MUI_COMPLEX_SCRIPT_FILTER))
        return FALSE;
    const DWORD merge=flags&merge_mask;
    if ((merge&MUI_THREAD_LANGUAGES) && merge!=MUI_THREAD_LANGUAGES)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    USHORT merged[MAX_MERGED_UI_LANGUAGES];
    ULONG length=0;
    const struct thread_languages *thread=thread_languages();
    if (thread) append_thread_ui_languages(merged,&length,thread->locales,thread->count,
                                          (merge&MUI_MERGE_SYSTEM_FALLBACK)!=0);
    if (merge!=MUI_THREAD_LANGUAGES)
    {
        const BOOL system_fallback=(merge&MUI_MERGE_SYSTEM_FALLBACK)!=0;
        RtlAcquireSRWLockShared(&preferred_ui_lock);
        append_thread_ui_languages(merged,&length,preferred_ui,preferred_ui_count,system_fallback);
        RtlReleaseSRWLockShared(&preferred_ui_lock);

        USHORT locales[MAX_PREFERRED_LANGUAGES+1];
        ULONG entries;
        if (merge!=MUI_MERGE_SYSTEM_FALLBACK)
        {
            entries=read_user_preferred_languages(locales,merge==(MUI_UI_FALLBACK));
            append_thread_ui_languages(merged,&length,locales,entries,system_fallback);
        }
        entries=read_system_preferred_languages(locales,!system_fallback);
        append_thread_ui_languages(merged,&length,locales,entries,TRUE);
    }
    return format_preferred_languages(flags,merged,length,count,buffer,size);
}

INT WINAPI GetUserDefaultLocaleName(WCHAR *name,INT capacity)
{
    return GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT,LOCALE_SNAME,name,capacity);
}
