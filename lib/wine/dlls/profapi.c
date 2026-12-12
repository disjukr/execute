#include <windows.h>
#include <shlobj.h>
#include <limits.h>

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
