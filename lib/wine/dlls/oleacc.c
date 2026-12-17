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
