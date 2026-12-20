/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Shell32 shlfileop.c and pidl.c entry points. All filesystem requests
 * use the guest's configured provider, including ancestor creation. */
static DWORD shell_create_folder(LPCWSTR path,const SECURITY_ATTRIBUTES *security)
{
    if (!CreateDirectoryW(path,(LPSECURITY_ATTRIBUTES)security)) return GetLastError();
#ifdef _WIN64
    SHChangeNotify(SHCNE_MKDIR,SHCNF_PATHW,path,NULL);
#endif
    return ERROR_SUCCESS;
}

int WINAPI SHCreateDirectoryExW(HWND owner,LPCWSTR path,const SECURITY_ATTRIBUTES *security)
{
    if (!path || !path[0] || (path[0]!=L'\\' && path[1]!=L':')) {
        SetLastError(ERROR_BAD_PATHNAME);
        return ERROR_BAD_PATHNAME;
    }
    DWORD status=shell_create_folder(path,security);
    if (status==ERROR_PATH_NOT_FOUND) {
        /* Retry missing drive ancestors, preserving extended drive paths.
         * The caller's security descriptor belongs to the final leaf. */
        UINT start=path[0]==L'\\' && path[1]==L'\\' && path[2]==L'?' && path[3]==L'\\' ? 4 : 0;
        UINT length=shell_path_length(path);
        if (length>start+3 && path[start+1]==L':' && path[start+2]==L'\\') {
            WCHAR *copy=HeapAlloc(GetProcessHeap(),0,((SIZE_T)length+1)*sizeof(WCHAR));
            if (!copy) status=ERROR_NOT_ENOUGH_MEMORY;
            else {
                for (UINT i=0;i<=length;++i) copy[i]=path[i];
                while (length>start+3 && copy[length-1]==L'\\') copy[--length]=0;
                for (UINT i=start+3;i<=length;++i) {
                    if (copy[i] && copy[i]!=L'\\') continue;
                    if (copy[i-1]==L'\\') continue;
                    copy[i]=0;
                    status=shell_create_folder(copy,i==length ? security : NULL);
                    if (i==length || (status && status!=ERROR_ALREADY_EXISTS && status!=ERROR_FILE_EXISTS))
                        break;
                    copy[i]=L'\\';
                }
                HeapFree(GetProcessHeap(),0,copy);
            }
        }
    }
    if (owner && status && status!=ERROR_ALREADY_EXISTS) status=ERROR_CANCELLED;
    SetLastError(status);
    return status;
}

int WINAPI SHCreateDirectory(HWND owner,LPCWSTR path)
{
    return SHCreateDirectoryExW(owner,path,NULL);
}

PIDLIST_ABSOLUTE WINAPI ILCreateFromPathW(LPCWSTR path)
{
    if (path && !*path) {
        WORD *desktop=shell_item_task_alloc(sizeof(WORD));
        if (desktop) *desktop=0;
        return (PIDLIST_ABSOLUTE)desktop;
    }
    PIDLIST_ABSOLUTE pidl=NULL;
    HRESULT status=SHILCreateFromPath(path,&pidl,NULL);
    if (FAILED(status)) {
        if (HRESULT_FACILITY(status)==FACILITY_WIN32) SetLastError(HRESULT_CODE(status));
        return NULL;
    }
    return pidl;
}

/* Shell32 ordinal 157 takes a wide string on Windows NT. */
#undef ILCreateFromPath
PIDLIST_ABSOLUTE WINAPI ILCreateFromPath(LPCWSTR path)
{
    return ILCreateFromPathW(path);
}
