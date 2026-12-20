/* Virtual namespace items have their own identity, independent of the
 * filesystem directory backing the user's Desktop. */
static LPCWSTR shell_virtual_label(const BYTE *item)
{
    BOOL desktop=!pidl_word(item);
    if (!desktop && (!shell_pidl_my_computer(item) || pidl_word(item+sizeof(shell_computer_item))))
        return NULL;
    switch (PRIMARYLANGID(GetUserDefaultUILanguage())) {
    case LANG_KOREAN: return desktop ? L"바탕 화면" : L"내 PC";
    case LANG_JAPANESE: return desktop ? L"デスクトップ" : L"PC";
    default: return desktop ? L"Desktop" : L"This PC";
    }
}

/* Wine shfldr_fs.c SHELL_FS_HideExtension. Query only the guest registry.
 * With no preference or class association the extension remains visible. */
#ifdef _WIN64
LSTATUS WINAPI ShellGuestRegistryOpen(HKEY,LPCWSTR,DWORD,REGSAM,PHKEY);
LSTATUS WINAPI ShellGuestRegistryQuery(HKEY,LPCWSTR,LPDWORD,LPDWORD,LPBYTE,LPDWORD);
LSTATUS WINAPI ShellGuestRegistryClose(HKEY);
#endif
static BOOL shell_hide_extension(LPCWSTR ext)
{
#ifndef _WIN64
    HMODULE module=GetModuleHandleW(L"advapi32.dll");
    if (!module) return FALSE;
    LSTATUS (WINAPI *ShellGuestRegistryOpen)(HKEY,LPCWSTR,DWORD,REGSAM,PHKEY)=
        (void *)GetProcAddress(module,"RegOpenKeyExW");
    LSTATUS (WINAPI *ShellGuestRegistryQuery)(HKEY,LPCWSTR,LPDWORD,LPDWORD,LPBYTE,LPDWORD)=
        (void *)GetProcAddress(module,"RegQueryValueExW");
    LSTATUS (WINAPI *ShellGuestRegistryClose)(HKEY)=(void *)GetProcAddress(module,"RegCloseKey");
    if (!ShellGuestRegistryOpen || !ShellGuestRegistryQuery || !ShellGuestRegistryClose) return FALSE;
#endif
    HKEY key;
    DWORD type,hide=0,size=sizeof(hide);
    LSTATUS status=ShellGuestRegistryOpen(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",0,KEY_QUERY_VALUE,&key);
    if (status==ERROR_SUCCESS) {
        status=ShellGuestRegistryQuery(key,L"HideFileExt",NULL,&type,(BYTE *)&hide,&size);
        ShellGuestRegistryClose(key);
        if (status==ERROR_SUCCESS && type==REG_DWORD && size==sizeof(hide) && hide) return TRUE;
    }
    if (ShellGuestRegistryOpen(HKEY_CLASSES_ROOT,ext,0,KEY_QUERY_VALUE,&key)) return FALSE;
    WCHAR cls[MAX_PATH+1];
    size=MAX_PATH*sizeof(WCHAR);
    status=ShellGuestRegistryQuery(key,L"",NULL,&type,(BYTE *)cls,&size);
    ShellGuestRegistryClose(key);
    if (status || type!=REG_SZ || size<sizeof(WCHAR) || size>MAX_PATH*sizeof(WCHAR) ||
        size%sizeof(WCHAR) || !cls[0]) return FALSE;
    cls[size/sizeof(WCHAR)]=0;
    if (ShellGuestRegistryOpen(HKEY_CLASSES_ROOT,cls,0,KEY_QUERY_VALUE,&key)) return FALSE;
    size=0;
    status=ShellGuestRegistryQuery(key,L"NeverShowExt",NULL,&type,NULL,&size);
    ShellGuestRegistryClose(key);
    return !status;
}

static UINT shell_display_length(LPCWSTR name,BOOL folder)
{
    UINT length=shell_path_length(name);
    if (!folder && name[0]!=L'.') {
        for (UINT i=length;i>1;--i) if (name[i-1]==L'.') {
            if (shell_hide_extension(name+i-1)) return i-1;
            break;
        }
    }
    return length;
}

static BOOL shell_file_info_metadata(LPCWSTR input, SHFILEINFOW *info, UINT flags)
{
    const SFGAOF requested=(flags & SHGFI_ATTR_SPECIFIED) ? info->dwAttributes : ~(SFGAOF)0;
    const DWORD saved=GetLastError();
    WCHAR decoded[MAX_PATH], path[MAX_PATH];
    BOOL folder;

    info->szDisplayName[0]=0;
    info->szTypeName[0]=0;
    info->iIcon=0;
    if (flags & SHGFI_PIDL) {
        LPCWSTR label=shell_virtual_label((const BYTE *)input);
        if (label) {
            if (flags&SHGFI_DISPLAYNAME) shell_strcpy(info->szDisplayName,label);
            if (flags&SHGFI_ATTRIBUTES)
                info->dwAttributes=requested&(SFGAO_FOLDER|SFGAO_FILESYSANCESTOR|SFGAO_HASSUBFOLDER);
            SetLastError(saved);
            return TRUE;
        }
        if (!shell_pidl_path((PCIDLIST_ABSOLUTE)input,decoded,NULL)) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return FALSE;
        }
        input=decoded;
    }

    /* This classifies an actual guest entry. Missing metadata cannot be
     * replaced by a PIDL type hint or by optimistic file/dir attributes. */
    HRESULT status=shell_item_resolve_path(input,path,&folder);
    if (FAILED(status)) {
        const DWORD error=HRESULT_FACILITY(status)==FACILITY_WIN32 ? HRESULT_CODE(status)
            : status==E_NOTIMPL ? ERROR_NOT_SUPPORTED : ERROR_GEN_FAILURE;
        SetLastError(error);
        return FALSE;
    }
    if (flags & SHGFI_DISPLAYNAME) {
        const WCHAR *name=shell_item_leaf_name(path);
        const UINT length=shell_display_length(name,folder);
        for (UINT i=0;i<length;++i) info->szDisplayName[i]=name[i];
        info->szDisplayName[length]=0;
    }
    if (flags & SHGFI_ATTRIBUTES) info->dwAttributes=shell_item_attributes(folder) & requested;
    SetLastError(saved);
    return TRUE;
}
