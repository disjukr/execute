/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define COBJMACROS
#define CONST_VTABLE
#include <initguid.h>
#include <windows.h>
#include <urlmon.h>
#include <shlwapi.h>
#include <servprov.h>
#include <stdlib.h>
#include <wchar.h>
#include "../../process/process-services.h"

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ERR(...) ((void)0)
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define URLMON_LockModule() ((void)0)
#define URLMON_UnlockModule() ((void)0)
#define wcsicmp _wcsicmp
#define lstrlenW wcslen
#define RegOpenKeyW(h,n,out) RegOpenKeyExW(h,n,0,KEY_READ,out)
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
void find_domain_name(const WCHAR *,DWORD,INT *);
static HRESULT get_zone_from_domains(IUri *,DWORD *);
static HRESULT get_zone_from_reg(LPCWSTR,DWORD *);

static void format_zone_key(WCHAR *out,const WCHAR *prefix,DWORD n,unsigned radix)
{
    WCHAR digits[10];
    unsigned len=0;
    while (*prefix) *out++=*prefix++;
    do {
        digits[len++]=L"0123456789ABCDEF"[n%radix];
    } while ((n/=radix));
    while (len) *out++=digits[--len];
    *out=0;
}

static HRESULT file_zone(IUri *uri,DWORD *zone,DWORD flags)
{
    BSTR host=NULL,url=NULL;
    HRESULT hr=IUri_GetHost(uri,&host);
    if (FAILED(hr)) return hr;
    BOOL remote=host && *host;
    SysFreeString(host);
    if (remote) return E_NOTIMPL;
    hr=IUri_GetAbsoluteUri(uri,&url);
    if (FAILED(hr)) return hr;
    /* Resolve through the guest's Wine path parser. No UNC paths, alternate
     * streams, devices or unknown file origins are assigned a local zone. */
    HMODULE paths=GetModuleHandleW(L"shlwapi.dll");
    if (!paths) paths=LoadLibraryW(L"shlwapi.dll");
    HRESULT (WINAPI *from_url)(LPCWSTR,LPWSTR,DWORD *,DWORD)=
        paths ? (void *)GetProcAddress(paths,"PathCreateFromUrlW") : NULL;
    WCHAR path[MAX_PATH]={0};
    DWORD size=ARRAY_SIZE(path);
    hr=from_url ? from_url(url,path,&size,0) : E_NOTIMPL;
    SysFreeString(url);
    if (FAILED(hr)) return hr;
    if (hr!=S_OK || size<3 || size>=ARRAY_SIZE(path) || path[1]!=':' || path[2]!='\\') return E_INVALIDARG;
    if ((flags&MUTZ_NOSAVEDFILECHECK) && !(flags&MUTZ_REQUIRESAVEDFILECHECK)) {
        /* The caller requested the URL's zone without the file's saved
         * origin. Only a known local guest volume can establish this. */
        if ((path[0]|32)<'a' || (path[0]|32)>'z' || wcslen(path)!=size) return E_INVALIDARG;
        for (DWORD i=3;i<size;i++)
            if (path[i]==':' || path[i]<' ') return E_INVALIDARG;
        const WCHAR root[]={path[0],':','\\',0};
        switch (GetDriveTypeW(root)) {
        case DRIVE_FIXED:
        case DRIVE_REMOVABLE:
        case DRIVE_CDROM:
        case DRIVE_RAMDISK:
            *zone=URLZONE_LOCAL_MACHINE;
            return S_OK;
        default:
            return E_ACCESSDENIED;
        }
    }
    DWORD id=GuiRequest(NULL,GUI_SHELL_STAT,6,(unsigned *)path);
    if (id>URLZONE_UNTRUSTED) return FAILED(id) ? id : E_ACCESSDENIED;
    *zone=id;
    return S_OK;
}

static HRESULT map_guest_uri(IUri *uri,DWORD *zone,IUri **ret,DWORD flags)
{
    *zone=URLZONE_INVALID;
    if (flags&MUTZ_ENFORCERESTRICTED) {
        *zone=URLZONE_UNTRUSTED;
        return S_OK;
    }
    if (flags&~(MUTZ_ISFILE|MUTZ_NOSAVEDFILECHECK|MUTZ_REQUIRESAVEDFILECHECK|MUTZ_DONT_USE_CACHE)) return E_NOTIMPL;
    DWORD scheme;
    HRESULT hr=IUri_GetScheme(uri,&scheme);
    if (FAILED(hr)) return hr;
    if (scheme==URL_SCHEME_FILE) hr=file_zone(uri,zone,flags);
    else if (scheme==URL_SCHEME_HTTP || scheme==URL_SCHEME_HTTPS || scheme==URL_SCHEME_FTP) {
        hr=get_zone_from_domains(uri,zone);
        if (hr==S_FALSE) {
            BSTR name=NULL;
            hr=IUri_GetSchemeName(uri,&name);
            if (SUCCEEDED(hr)) hr=get_zone_from_reg(name,zone);
            SysFreeString(name);
        }
    } else return E_NOTIMPL;
    if (FAILED(hr)) return hr;
    if (*zone==URLZONE_INVALID) return E_INVALIDARG;
    if (ret) {
        IUri_AddRef(uri);
        *ret=uri;
    }
    return S_OK;
}

static HRESULT map_guest_url(LPCWSTR url,DWORD *zone,LPWSTR *ret,DWORD flags)
{
    IUri *uri;
    *zone=URLZONE_INVALID;
    HRESULT hr=CreateUri(url,Uri_CREATE_ALLOW_IMPLICIT_FILE_SCHEME,0,&uri);
    if (FAILED(hr)) return hr;
    hr=map_guest_uri(uri,zone,NULL,flags);
    IUri_Release(uri);
    if (SUCCEEDED(hr) && ret) {
        SIZE_T size=(wcslen(url)+1)*sizeof(WCHAR);
        if (!(*ret=CoTaskMemAlloc(size))) return E_OUTOFMEMORY;
        memcpy(*ret,url,size);
    }
    return hr;
}

#define map_url_to_zone(url,zone,ret) map_guest_url(url,zone,ret,0)
#define map_uri_to_zone(uri,zone,ret) map_guest_uri(uri,zone,ret,0)
#include "wine-urlmon-security.inc"
