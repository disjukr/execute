/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Per-user AppContainer name mappings. Only the guest registry is involved.
 * A mapping does not install a package, create a token or grant access. */
static HRESULT container_mapping_path(PSID value,WCHAR *path)
{
    static const WCHAR prefix[]=L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\"
                                 L"CurrentVersion\\AppContainer\\Mappings\\";
    static const SID_IDENTIFIER_AUTHORITY authority={SECURITY_APP_PACKAGE_AUTHORITY};
    const SID *sid=value;
    if (!sid || !execute_IsValidSid(value) || sid->SubAuthorityCount!=SECURITY_APP_PACKAGE_RID_COUNT ||
        sid->SubAuthority[0]!=SECURITY_APP_PACKAGE_BASE_RID) return E_INVALIDARG;
    for (unsigned i=0;i<sizeof(authority.Value);i++)
        if (sid->IdentifierAuthority.Value[i]!=authority.Value[i]) return E_INVALIDARG;
    unsigned start=ARRAY_SIZE(prefix)-1;
    for (unsigned i=0;i<start;i++) path[i]=prefix[i];
    UNICODE_STRING text={0,(MAX_PATH-start)*sizeof(WCHAR),path+start};
    NTSTATUS status=guest_sid_string(&text,value,FALSE);
    return status ? HRESULT_FROM_NT(status) : S_OK;
}

HRESULT WINAPI AppContainerRegisterSid(PSID value,PCWSTR moniker,PCWSTR display_name)
{
    WCHAR path[MAX_PATH];
    HRESULT hr=container_mapping_path(value,path);
    if (FAILED(hr)) return hr;
    if (!moniker || !*moniker || !display_name) return E_INVALIDARG;
    unsigned length=0,display_length=0;
    while (moniker[length]) if (++length>64) return E_INVALIDARG;
    while (display_name[display_length]) if (++display_length>=32767) return E_INVALIDARG;

    HKEY key;
    DWORD disposition;
    LSTATUS error=RegCreateKeyExW(HKEY_CURRENT_USER,path,0,NULL,0,KEY_SET_VALUE,NULL,&key,&disposition);
    if (error) return HRESULT_FROM_WIN32(error);
    if (disposition==REG_OPENED_EXISTING_KEY) {
        RegCloseKey(key);
        return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
    }
    /* Publish the moniker last so a concurrent lookup cannot see a
     * registration whose display name has not yet been written. */
    error=RegSetValueExW(key,L"DisplayName",0,REG_SZ,(const BYTE *)display_name,
                         (display_length+1)*sizeof(WCHAR));
    if (!error) error=RegSetValueExW(key,L"Moniker",0,REG_SZ,(const BYTE *)moniker,(length+1)*sizeof(WCHAR));
    RegCloseKey(key);
    if (error) execute_RegDeleteKeyW(HKEY_CURRENT_USER,path);
    return HRESULT_FROM_WIN32(error);
}

HRESULT WINAPI AppContainerUnregisterSid(PSID value)
{
    WCHAR path[MAX_PATH];
    HRESULT hr=container_mapping_path(value,path);
    if (FAILED(hr)) return hr;
    LSTATUS error=execute_RegDeleteKeyW(HKEY_CURRENT_USER,path);
    return HRESULT_FROM_WIN32(error);
}

HRESULT WINAPI AppContainerLookupMoniker(PSID value,PWSTR *result)
{
    WCHAR path[MAX_PATH],moniker[65];
    if (!result) return E_INVALIDARG;
    *result=NULL;
    HRESULT hr=container_mapping_path(value,path);
    if (FAILED(hr)) return hr;
    HKEY key;
    LSTATUS error=RegOpenKeyExW(HKEY_CURRENT_USER,path,0,KEY_QUERY_VALUE,&key);
    if (error) return HRESULT_FROM_WIN32(error);
    DWORD type,size=sizeof(moniker);
    error=RegQueryValueExW(key,L"Moniker",NULL,&type,(BYTE *)moniker,&size);
    RegCloseKey(key);
    if (error) return HRESULT_FROM_WIN32(error);
    if (type!=REG_SZ || size<2*sizeof(WCHAR) || size>sizeof(moniker) || size%sizeof(WCHAR) ||
        moniker[size/sizeof(WCHAR)-1]) return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    for (unsigned i=0;i+1<size/sizeof(WCHAR);i++)
        if (!moniker[i]) return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    *result=HeapAlloc(GetProcessHeap(),0,size);
    if (!*result) return E_OUTOFMEMORY;
    for (unsigned i=0;i<size/sizeof(WCHAR);i++) (*result)[i]=moniker[i];
    return S_OK;
}

void WINAPI AppContainerFreeMemory(void *memory)
{
    if (memory) HeapFree(GetProcessHeap(),0,memory);
}
