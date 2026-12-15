/* Wine's locale descriptors identify International registry overrides. Query
 * the launch's provider directly, so a provider change is visible on the next
 * call. There is no guest-wide registry-backed locale cache. */
LSTATUS WINAPI execute_RegGetValueW(HKEY,LPCWSTR,LPCWSTR,DWORD,LPDWORD,LPVOID,LPDWORD);

LSTATUS WINAPI QueryGuestRegistryPathW(HKEY,LPCWSTR,LPCWSTR,LPDWORD,LPBYTE,LPDWORD);

static int locale_return_reg_string(struct registry_entry *entry,LCTYPE type,WCHAR *out,int len)
{
    WCHAR path[80]=L"Control Panel\\International";
    WCHAR value[80];
    DWORD bytes=sizeof(value);
    if (type & LOCALE_NOUSEROVERRIDE) return -1;
    if (entry->subkey) {
        SIZE_T pos=locale_wide_length(path);
        path[pos++]=L'\\';
        locale_wide_copy(path+pos,entry->subkey);
    }
    /* Read ordinary strings in one provider request. Keep Wine's expansion
     * and terminator repair for other forms, and the legacy provider path. */
    DWORD kind=REG_NONE;
    LSTATUS status=QueryGuestRegistryPathW(HKEY_CURRENT_USER,path,entry->value,&kind,(BYTE *)value,&bytes);
    if (status==ERROR_NOT_SUPPORTED || status==ERROR_MORE_DATA || (!status && (kind!=REG_SZ || !bytes ||
        bytes%sizeof(WCHAR) || bytes>sizeof(value) || value[bytes/sizeof(WCHAR)-1]))) {
        bytes=sizeof(value);
        status=execute_RegGetValueW(HKEY_CURRENT_USER,path,entry->value,RRF_RT_REG_SZ,NULL,value,&bytes);
    }
    if (status || !bytes || (bytes%sizeof(WCHAR)) || bytes>sizeof(value) || value[bytes/sizeof(WCHAR)-1])
        return -1;
    return locale_return_data(value,locale_wide_length(value)+1,type,out,len);
}
