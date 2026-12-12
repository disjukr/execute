#include <windows.h>
#include <shlobj.h>
#include <limits.h>

/* The native ordinal wraps RtlDestroyEnvironment. Wine allocates and frees
 * those environment blocks on the process heap. */
HRESULT WINAPI DestroyProfileEnvironment(WCHAR *environment)
{
    if (!environment) return E_INVALIDARG;
    return HeapFree(GetProcessHeap(),0,environment) ? S_OK : E_INVALIDARG;
}

/* Selector 7 reads the profile's AppData value. Use the guest's roaming
 * known folder so profile redirection follows the same rules as Shell32. */
HRESULT WINAPI GetProfileFolderPath(DWORD selector,HANDLE token,WCHAR *path,SIZE_T capacity)
{
    if (!path || !capacity || capacity>INT_MAX) return E_INVALIDARG;
    if (selector!=7 || token) return E_NOTIMPL;

    WCHAR folder[MAX_PATH];
    HRESULT status=SHGetFolderPathW(NULL,CSIDL_APPDATA|CSIDL_FLAG_DONT_VERIFY,
                                    NULL,SHGFP_TYPE_CURRENT,folder);
    if (FAILED(status)) return status;
    SIZE_T i=0;
    while (i+1<capacity && folder[i]) {
        path[i]=folder[i];
        ++i;
    }
    path[i]=0;
    return folder[i] ? HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) : S_OK;
}

HRESULT WINAPI OpenAppContainerRegistryKey(const WCHAR *container,const WCHAR *child,
                                            const WCHAR *subkey,REGSAM access,HKEY *result)
{
    static const WCHAR root[]=L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppContainer\\Storage\\";
    if (!container || !result) return E_INVALIDARG;
    const WCHAR *parts[]={root,container,child ? L"\\Children\\" : L"",child ? child : L"",
                          subkey ? L"\\" : L"",subkey ? subkey : L""};
    SIZE_T length=0;
    for (UINT i=0;i<ARRAYSIZE(parts);++i) {
        for (const WCHAR *p=parts[i];*p;++p)
            if (++length>=0x7fff) return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
    }
    HANDLE heap=GetProcessHeap();
    WCHAR *path=HeapAlloc(heap,0,(length+1)*sizeof(*path));
    if (!path) return E_OUTOFMEMORY;

    WCHAR *end=path;
    for (UINT i=0;i<ARRAYSIZE(parts);++i)
        for (const WCHAR *p=parts[i];*p;++p) *end++=*p;
    *end=0;
    LSTATUS error=RegOpenKeyExW(HKEY_CURRENT_USER,path,0,access,result);
    HeapFree(heap,0,path);
    return HRESULT_FROM_WIN32(error);
}
