/* The filesystem portion of Wine's legacy shellpath.c CSIDL adapters.
 * Use the same verified, optionally redirected locations as known folders.
 * A request to create a directory may only return an already existing one. */
static const GUID *shell_csidl_folder(int csidl)
{
    switch (csidl) {
    case CSIDL_DESKTOP:
    case CSIDL_DESKTOPDIRECTORY: return &FOLDERID_Desktop;
    case CSIDL_PERSONAL: return &FOLDERID_Documents;
    case CSIDL_FAVORITES: return &FOLDERID_Favorites;
    case CSIDL_RECENT: return &FOLDERID_Recent;
    case CSIDL_MYMUSIC: return &FOLDERID_Music;
    case CSIDL_MYVIDEO: return &FOLDERID_Videos;
    case CSIDL_MYPICTURES: return &FOLDERID_Pictures;
    case CSIDL_PROFILE: return &FOLDERID_Profile;
    case CSIDL_APPDATA: return &FOLDERID_RoamingAppData;
    case CSIDL_LOCAL_APPDATA: return &FOLDERID_LocalAppData;
    case CSIDL_COMMON_APPDATA: return &FOLDERID_ProgramData;
    case CSIDL_WINDOWS: return &FOLDERID_Windows;
    case CSIDL_FONTS: return &FOLDERID_Fonts;
    case CSIDL_SYSTEM: return &FOLDERID_System;
    case CSIDL_SYSTEMX86: return &FOLDERID_SystemX86;
    case CSIDL_PROGRAM_FILES: return &FOLDERID_ProgramFiles;
    case CSIDL_PROGRAM_FILESX86: return &FOLDERID_ProgramFilesX86;
    default: return NULL;
    }
}

static HRESULT shell_csidl_resolve(int folder, DWORD type, HANDLE token, PWSTR *path)
{
    *path=NULL;
    const int valid=0xff|CSIDL_FLAG_CREATE|CSIDL_FLAG_DONT_VERIFY|CSIDL_FLAG_NO_ALIAS;
    if ((folder & ~valid) || (type!=SHGFP_TYPE_CURRENT && type!=SHGFP_TYPE_DEFAULT))
        return E_INVALIDARG;
    if (token) return E_NOTIMPL;
    const GUID *id=shell_csidl_folder(folder&0xff);
    if (!id) return E_NOTIMPL;

    DWORD flags=type==SHGFP_TYPE_DEFAULT ? KF_FLAG_DEFAULT_PATH : 0;
    if ((folder&CSIDL_FLAG_DONT_VERIFY) && !(folder&CSIDL_FLAG_CREATE))
        flags|=KF_FLAG_DONT_VERIFY;
    if (folder&CSIDL_FLAG_NO_ALIAS) flags|=KF_FLAG_NO_ALIAS;
    return SHGetKnownFolderPath(id,flags,NULL,path);
}

HRESULT WINAPI SHGetFolderPathW(HWND owner,int folder,HANDLE token,DWORD type,LPWSTR output)
{
    if (!output) return E_INVALIDARG;
    output[0]=0;
    PWSTR path;
    HRESULT status=shell_csidl_resolve(folder,type,token,&path);
    if (FAILED(status)) return status;
    UINT length=shell_path_length(path);
    for (UINT i=0;i<=length;++i) output[i]=path[i];
    shell_item_task_free(path);
    return S_OK;
}

BOOL WINAPI SHGetSpecialFolderPathW(HWND owner,LPWSTR output,int folder,BOOL create)
{
    return SHGetFolderPathW(owner,folder|(create ? CSIDL_FLAG_CREATE : 0),
                            NULL,SHGFP_TYPE_CURRENT,output)==S_OK;
}

static HRESULT shell_csidl_location(int folder,HANDLE token,DWORD reserved,PIDLIST_ABSOLUTE *output,
                                    BOOL from_desktop)
{
    if (!output) return E_INVALIDARG;
    *output=NULL;
    if (reserved) return E_INVALIDARG;

    if (folder==CSIDL_DESKTOP && !token) {
        /* The desktop namespace's actual root is the empty PIDL. Asking
         * for CSIDL_DESKTOPDIRECTORY instead yields a filesystem ID list. */
        WORD *desktop=shell_item_task_alloc(sizeof(*desktop));
        if (!desktop) return E_OUTOFMEMORY;
        *desktop=0;
        *output=(PIDLIST_ABSOLUTE)desktop;
        return S_OK;
    }

    PWSTR path;
    HRESULT status=shell_csidl_resolve(folder,SHGFP_TYPE_CURRENT,token,&path);
    if (FAILED(status)) return status;
    WCHAR canonical[MAX_PATH];
    BOOL valid=shell_exec_path(path,canonical,FALSE);
    shell_item_task_free(path);
    if (!valid) return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
    if (canonical[0]>=L'a' && canonical[0]<=L'z') canonical[0]-=L'a'-L'A';
    *output=shell_item_path_pidl_ex(canonical,TRUE,from_desktop);
    return *output ? S_OK : E_OUTOFMEMORY;
}

HRESULT WINAPI SHGetFolderLocation(HWND owner,int folder,HANDLE token,DWORD reserved,PIDLIST_ABSOLUTE *output)
{
    return shell_csidl_location(folder,token,reserved,output,FALSE);
}

HRESULT WINAPI SHGetSpecialFolderLocation(HWND owner,int folder,PIDLIST_ABSOLUTE *output)
{
    return SHGetFolderLocation(owner,folder,NULL,0,output);
}

/* Wine Shell32 #89 forwards the CSIDL and optional CREATE flag to the
 * special-folder location parser. Only return identities that this guest
 * can really represent. CREATE can find an existing directory but cannot
 * create a missing one; a physical PIDL always requires a verified stat. */
PIDLIST_ABSOLUTE WINAPI SHCloneSpecialIDList(HWND owner,int csidl,BOOL create)
{
    DWORD folder=(DWORD)csidl;
    const DWORD valid=0xff|CSIDL_FLAG_CREATE|CSIDL_FLAG_DONT_VERIFY|CSIDL_FLAG_NO_ALIAS;
    if (folder&~valid) return NULL;
    const DWORD id=folder&0xff;
    PIDLIST_ABSOLUTE output=NULL;
    if (id==CSIDL_DESKTOP)
        return SUCCEEDED(SHGetSpecialFolderLocation(owner,CSIDL_DESKTOP,&output)) ? output : NULL;
    /* My Documents is a virtual ID list here, not the physical path that the
     * older guest SHGetFolderLocation adapter happens to expose. */
    if (id==CSIDL_PERSONAL || !shell_csidl_folder(id)) return NULL;
    if (create) folder|=CSIDL_FLAG_CREATE;
    if ((folder&CSIDL_FLAG_DONT_VERIFY) && !(folder&CSIDL_FLAG_CREATE)) return NULL;
    return SUCCEEDED(shell_csidl_location(folder,NULL,0,&output,TRUE)) ? output : NULL;
}
