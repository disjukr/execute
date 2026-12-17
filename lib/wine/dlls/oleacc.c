/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Standard Wine window and client objects for the guest desktop. */
#define COBJMACROS
#define INITGUID
#define CONST_VTABLE
#include <windows.h>
#include <oleacc.h>
#include <servprov.h>
#include <commctrl.h>
#include <assert.h>

#define ARRAY_SIZE ARRAYSIZE
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define NAVDIR_INTERNAL_HWND 10
#define wcsicmp _wcsicmp
DEFINE_GUID(SID_AccFromDAWrapper, 0x33f139ee, 0xe509, 0x47f7, 0xbf,0x39, 0x83,0x76,0x44,0xf7,0x45,0x76);

/* WM_GETOBJECT returns a one-use atom, never a guest pointer. The browser
 * COM service can marshal local table references within the process. Keep
 * the stream in that process and revoke its strong reference on retrieval. */
#define RESULT_FIRST 0xc000
static IStream *results[0x10000-RESULT_FIRST];
static LONG result_index;

static void release_result(IStream *stream)
{
    LARGE_INTEGER zero={0};
    IStream_Seek(stream,zero,STREAM_SEEK_SET,NULL);
    CoReleaseMarshalData(stream);
    IStream_Release(stream);
}

LRESULT WINAPI LresultFromObject(REFIID iid,WPARAM param,IUnknown *object)
{
    IStream *stream;
    if (!object || !iid) return E_INVALIDARG;
    HRESULT hr=CreateStreamOnHGlobal(NULL,TRUE,&stream);
    if (FAILED(hr)) return hr;
    hr=CoMarshalInterface(stream,iid,object,MSHCTX_LOCAL,NULL,MSHLFLAGS_TABLESTRONG);
    if (FAILED(hr)) {
        IStream_Release(stream);
        return hr;
    }
    unsigned start=InterlockedIncrement(&result_index);
    for (unsigned i=0;i<ARRAYSIZE(results);++i) {
        unsigned slot=(start+i)%ARRAYSIZE(results);
        if (!InterlockedCompareExchangePointer((void **)&results[slot],stream,NULL))
            return RESULT_FIRST+slot;
    }
    release_result(stream);
    return E_OUTOFMEMORY;
}

HRESULT WINAPI ObjectFromLresult(LRESULT result,REFIID iid,WPARAM param,void **out)
{
    if (!out || !iid) return E_INVALIDARG;
    *out=NULL;
    if (result<RESULT_FIRST || result>0xffff) return E_FAIL;
    IStream *stream=InterlockedExchangePointer((void **)&results[result-RESULT_FIRST],NULL);
    if (!stream) return E_FAIL;
    LARGE_INTEGER zero={0};
    HRESULT hr=IStream_Seek(stream,zero,STREAM_SEEK_SET,NULL);
    if (SUCCEEDED(hr)) hr=CoUnmarshalInterface(stream,iid,out);
    release_result(stream);
    return hr;
}

#include "wine-oleacc.inc"

HRESULT WINAPI DllGetClassObject(REFCLSID clsid,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!IsEqualGUID(clsid,&CLSID_AccPropServices)) return CLASS_E_CLASSNOTAVAILABLE;
    return get_accpropservices_factory(iid,out);
}

HRESULT WINAPI DllCanUnloadNow(void)
{
    /* Wine's factory and property service are process-lifetime singletons. */
    return S_FALSE;
}

HRESULT create_client_object(HWND hwnd,const IID *iid,void **out)
{
    return create_class_client(hwnd,0,iid,out);
}

/* A custom control can request a standard proxy for a different class.
 * The class selects the client role even when id is not OBJID_CLIENT. */
HRESULT WINAPI CreateStdAccessibleProxyW(HWND hwnd,LPCWSTR name,LONG id,REFIID iid,void **out)
{
    static const struct { LPCWSTR name; LONG role; } proxies[] = {
        {WC_EDITW,ROLE_SYSTEM_TEXT}, {L"RichEdit",ROLE_SYSTEM_TEXT},
        {L"RichEdit20A",ROLE_SYSTEM_TEXT}, {L"RichEdit20W",ROLE_SYSTEM_TEXT},
        {WC_STATICW,ROLE_SYSTEM_STATICTEXT}, {WC_BUTTONW,ROLE_SYSTEM_PUSHBUTTON},
        {WC_LISTBOXW,ROLE_SYSTEM_LIST}, {WC_COMBOBOXW,ROLE_SYSTEM_COMBOBOX},
        {WC_SCROLLBARW,ROLE_SYSTEM_SCROLLBAR}, {L"MDIClient",ROLE_SYSTEM_CLIENT},
        {L"#32768",ROLE_SYSTEM_MENUPOPUP}, {L"#32769",ROLE_SYSTEM_CLIENT},
        {L"#32770",ROLE_SYSTEM_DIALOG}, {L"#32771",ROLE_SYSTEM_LIST},
        {STATUSCLASSNAMEW,ROLE_SYSTEM_STATUSBAR}, {TOOLBARCLASSNAMEW,ROLE_SYSTEM_TOOLBAR},
        {PROGRESS_CLASSW,ROLE_SYSTEM_PROGRESSBAR}, {ANIMATE_CLASSW,ROLE_SYSTEM_ANIMATION},
        {WC_TABCONTROLW,ROLE_SYSTEM_PAGETABLIST}, {HOTKEY_CLASSW,ROLE_SYSTEM_HOTKEYFIELD},
        {WC_HEADERW,ROLE_SYSTEM_LIST}, {TRACKBAR_CLASSW,ROLE_SYSTEM_SLIDER},
        {WC_LISTVIEWW,ROLE_SYSTEM_LIST}, {UPDOWN_CLASSW,ROLE_SYSTEM_SPINBUTTON},
        {TOOLTIPS_CLASSW,ROLE_SYSTEM_TOOLTIP}, {WC_TREEVIEWW,ROLE_SYSTEM_OUTLINE},
        {DATETIMEPICK_CLASSW,ROLE_SYSTEM_DROPLIST}, {WC_IPADDRESSW,ROLE_SYSTEM_IPADDRESS},
    };
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!name || !iid) return E_INVALIDARG;
    for (unsigned i=0;i<ARRAYSIZE(proxies);++i)
        if (!_wcsicmp(proxies[i].name,name))
            return create_class_client(hwnd,proxies[i].role,iid,out);
    return E_FAIL;
}

HRESULT WINAPI CreateStdAccessibleProxyA(HWND hwnd,LPCSTR name,LONG id,REFIID iid,void **out)
{
    WCHAR wide[256];
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!name || !iid) return E_INVALIDARG;
    if (!MultiByteToWideChar(CP_ACP,0,name,-1,wide,ARRAYSIZE(wide))) return E_FAIL;
    return CreateStdAccessibleProxyW(hwnd,wide,id,iid,out);
}
