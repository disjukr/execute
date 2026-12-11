/* Guest bindings for pinned Wine URLMON monikers.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define COBJMACROS
#define CONST_VTABLE
#include <initguid.h>
#include <windows.h>
#include <urlmon.h>
#include <shlwapi.h>
#include <stdlib.h>

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

/* These two declarations in MinGW's urlmon.h lack the IDL definitions. */
DEFINE_GUID(IID_IAsyncMoniker, 0x79eac9d3, 0xbaf9, 0x11ce, 0x8c, 0x82, 0, 0xaa, 0, 0x4b, 0xa9, 0x0b);
DEFINE_GUID(CLSID_StdURLMoniker, 0x79eac9e0, 0xbaf9, 0x11ce, 0x8c, 0x82, 0, 0xaa, 0, 0x4b, 0xa9, 0x0b);

HRESULT WINAPI PrivateCoInternetCombineIUri(IUri *, IUri *, DWORD, IUri **, DWORD_PTR);
IBindStatusCallback *bsc_from_bctx(IBindCtx *);

static HRESULT WINAPI combine_uri_with_text(IUri *base, LPCWSTR text, DWORD flags,
                                            IUri **combined, DWORD_PTR reserved)
{
    IUri *relative;
    HRESULT result = CreateUri(text, Uri_CREATE_ALLOW_RELATIVE | Uri_CREATE_ALLOW_IMPLICIT_FILE_SCHEME, 0, &relative);
    if (FAILED(result))
    {
        *combined = NULL;
        return result;
    }
    /* Use Wine's built-in combination path without protocol registrations.
     * The final argument is COMBINE_URI_FORCE_FLAG_USE in iertutil. */
    result = PrivateCoInternetCombineIUri(base, relative, flags, combined, 1);
    IUri_Release(relative);
    return result;
}

#define CoInternetCombineUrlEx combine_uri_with_text
#define CoInternetCombineIUri PrivateCoInternetCombineIUri
#define lstrcpyW wcscpy
#define lstrlenW wcslen

/* Hold the loaded module until process exit. A returned file stream retains
 * a SHCORE vtable after BindToStorage returns. */
static FARPROC load_binding_proc(HMODULE *slot, const WCHAR *library, const char *name)
{
    HMODULE module = InterlockedCompareExchangePointer((void **)slot, NULL, NULL);
    if (!module)
    {
        HMODULE loaded = LoadLibraryW(library);
        if (!loaded) return NULL;
        module = InterlockedCompareExchangePointer((void **)slot, loaded, NULL);
        if (module) FreeLibrary(loaded);
        else module = loaded;
    }
    return GetProcAddress(module, name);
}

static HRESULT WINAPI moniker_create_bind_ctx(DWORD reserved, IBindCtx **out)
{
    static HMODULE ole32;
    typedef HRESULT (WINAPI *create_fn)(DWORD, IBindCtx **);
    create_fn create = (create_fn)load_binding_proc(&ole32, L"ole32.dll", "CreateBindCtx");
    return create ? create(reserved, out) : E_NOTIMPL;
}

#define CreateBindCtx moniker_create_bind_ctx

static HRESULT bind_to_storage(IUri *uri, IBindCtx *context, REFIID iid, void **out)
{
    static HMODULE shcore, shlwapi;
    typedef HRESULT (WINAPI *path_fn)(LPCWSTR, LPWSTR, DWORD *, DWORD);
    typedef HRESULT (WINAPI *stream_fn)(LPCWSTR, DWORD, DWORD, BOOL, IStream *, IStream **);
    DWORD scheme;
    DWORD path_length = MAX_PATH;
    BSTR url;
    WCHAR path[MAX_PATH];
    IStream *stream;
    HRESULT result;
    IBindStatusCallback *callback;
    path_fn get_path;
    stream_fn open_stream;

    if (!iid) return E_INVALIDARG;
    if (!IsEqualIID(iid, &IID_IStream) && !IsEqualIID(iid, &IID_IUnknown)) return E_NOINTERFACE;
    if (FAILED(IUri_GetScheme(uri, &scheme)) || scheme != URL_SCHEME_FILE) return E_NOTIMPL;
    callback = bsc_from_bctx(context);
    if (callback)
    {
        IBindStatusCallback_Release(callback);
        return E_NOTIMPL;
    }

    get_path = (path_fn)load_binding_proc(&shlwapi, L"shlwapi.dll", "PathCreateFromUrlW");
    open_stream = (stream_fn)load_binding_proc(&shcore, L"shcore.dll", "SHCreateStreamOnFileEx");
    if (!get_path || !open_stream) return E_NOTIMPL;
    result = IUri_GetAbsoluteUri(uri, &url);
    if (FAILED(result)) return result;
    result = get_path(url, path, &path_length, 0);
    SysFreeString(url);
    if (FAILED(result)) return result;
    result = open_stream(path, STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, NULL, &stream);
    if (SUCCEEDED(result)) *out = stream;
    return result;
}

static HRESULT bind_to_object(IMoniker *moniker, IUri *uri, IBindCtx *context, REFIID iid, void **out)
{
    /* URL protocol activation needs a binding engine. The Wine moniker
     * still looks up objects in a caller-supplied running-object table. */
    *out = NULL;
    return E_NOTIMPL;
}

#include "wine-urlmon-moniker.inc"
