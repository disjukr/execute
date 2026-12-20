/* SPDX-License-Identifier: LGPL-2.1-or-later
 * In-process OLE embedding over the guest's class factories and storage.
 * Based on Wine dlls/ole32/ole2.c, with native client-site ordering. */
#define _OLE32_
#define INITGUID
#define COBJMACROS
#include <windows.h>
#include <ole2.h>

#define TRACE(...) ((void)0)
#include "wine-runnable.inc"
#undef TRACE

static HRESULT initialize_object(IUnknown *object,IOleClientSite *site,IStorage *storage)
{
    IOleObject *ole=NULL;
    IPersistStorage *persist;
    DWORD flags=0;
    HRESULT hr=S_OK;
    if (site) {
        hr=IUnknown_QueryInterface(object,&IID_IOleObject,(void **)&ole);
        if (FAILED(hr)) return hr;
        if (FAILED(IOleObject_GetMiscStatus(ole,DVASPECT_CONTENT,&flags))) flags=0;
        if (flags&OLEMISC_SETCLIENTSITEFIRST) hr=IOleObject_SetClientSite(ole,site);
    }
    if (SUCCEEDED(hr)) {
        hr=IUnknown_QueryInterface(object,&IID_IPersistStorage,(void **)&persist);
        if (SUCCEEDED(hr)) {
            hr=IPersistStorage_InitNew(persist,storage);
            IPersistStorage_Release(persist);
        }
    }
    if (ole) {
        if (SUCCEEDED(hr) && !(flags&OLEMISC_SETCLIENTSITEFIRST)) hr=IOleObject_SetClientSite(ole,site);
        IOleObject_Release(ole);
    }
    return hr;
}

static HRESULT prime_presentation(IUnknown *object,FORMATETC *format)
{
    HRESULT hr=OleRun(object);
    if (FAILED(hr)) return hr;
    IOleCache *cache;
    if (FAILED(IUnknown_QueryInterface(object,&IID_IOleCache,(void **)&cache))) return hr;
    FORMATETC fallback={0,NULL,DVASPECT_CONTENT,-1,TYMED_NULL};
    DWORD connection;
    hr=IOleCache_Cache(cache,format ? format : &fallback,ADVF_PRIMEFIRST,&connection);
    IOleCache_Release(cache);
    if (FAILED(hr)) {
        IOleObject *ole;
        if (SUCCEEDED(IUnknown_QueryInterface(object,&IID_IOleObject,(void **)&ole))) {
            IOleObject_Close(ole,OLECLOSE_NOSAVE);
            IOleObject_Release(ole);
        }
    }
    return hr;
}

HRESULT WINAPI OleCreate(REFCLSID clsid,REFIID iid,DWORD render,FORMATETC *format,
                         IOleClientSite *site,IStorage *storage,void **result)
{
    if (!result) return E_POINTER;
    *result=NULL;
    if (!clsid || !iid || !storage || render>OLERENDER_ASIS ||
        (render==OLERENDER_FORMAT && !format)) return E_INVALIDARG;
    IUnknown *object=NULL;
    HRESULT hr=CoCreateInstance(clsid,NULL,CLSCTX_INPROC_SERVER|CLSCTX_INPROC_HANDLER,iid,(void **)&object);
    if (FAILED(hr)) return hr;
    hr=IStorage_SetClass(storage,clsid);
    if (SUCCEEDED(hr)) hr=initialize_object(object,site,storage);
    if (SUCCEEDED(hr) && (render==OLERENDER_DRAW || render==OLERENDER_FORMAT))
        hr=prime_presentation(object,format);
    if (FAILED(hr)) IUnknown_Release(object);
    else *result=object;
    return hr;
}
