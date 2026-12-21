/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <mftransform.h>
/* strmif.h (via evr.h) repeats this unguarded SDK struct. */
#define CodecAPIEventData CodecAPIEventData_icodecapi
#include <icodecapi.h>
#undef CodecAPIEventData
#include <codecapi.h>
#include <evr.h>
#include <d3d11.h>
#include <d3d12.h>
#include <ks.h>
#include <ksmedia.h>
#include <strsafe.h>
#include "../video-codec.h"
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)

/* Wine attributes only use equality, with the MF attribute types below. */
static int compare_attribute(const PROPVARIANT *a,const PROPVARIANT *b)
{
    if (a->vt!=b->vt) return 1;
    switch (a->vt) {
        case VT_EMPTY: return 0;
        case VT_UI4: return a->ulVal!=b->ulVal;
        case VT_UI8: return a->uhVal.QuadPart!=b->uhVal.QuadPart;
        case VT_R8: return a->dblVal!=b->dblVal;
        case VT_CLSID: return !IsEqualGUID(a->puuid,b->puuid);
        case VT_UNKNOWN: return a->punkVal!=b->punkVal;
        case VT_LPWSTR: return lstrcmpW(a->pwszVal,b->pwszVal);
        case VT_VECTOR|VT_UI1: return a->caub.cElems!=b->caub.cElems ||
            (a->caub.cElems && memcmp(a->caub.pElems,b->caub.pElems,a->caub.cElems));
        default: return 1;
    }
}
static HRESULT copy_blob(const PROPVARIANT *value,UINT8 *buf,UINT32 size)
{
    if (size && !buf) return E_POINTER;
    if (size) memcpy(buf,value->caub.pElems,size);
    return S_OK;
}
/* Hold the callback result through Invoke. The subscriber is allowed to
 * call EndGetEvent and register the next request before it returns. */
static DWORD WINAPI dispatch_callback(void *context)
{
    MFASYNCRESULT *result=context;
    IMFAsyncCallback_Invoke(result->pCallback,&result->AsyncResult);
    IMFAsyncResult_Release(&result->AsyncResult);
    return 0;
}
static BOOL queue_callback(IMFAsyncResult *result)
{
    IMFAsyncResult_AddRef(result);
    if (QueueUserWorkItem(dispatch_callback,result,WT_EXECUTEDEFAULT)) return TRUE;
    IMFAsyncResult_Release(result);
    return FALSE;
}
static HRESULT create_encoder(UINT,IMFTransform **);
static void shutdown_encoder(IMFTransform *);
#include "wine-mf-objects.inc"
#include "mfplat-encoder.inc"

HRESULT WINAPI MFCreateDXGISurfaceBuffer(REFIID iid,IUnknown *surface,UINT subresource,
        BOOL bottom_up,IMFMediaBuffer **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}

static LONG mf_users;
HRESULT WINAPI MFStartup(ULONG version,DWORD flags)
{
    if (version!=MAKELONG(MF_API_VERSION,1) && version!=MAKELONG(MF_API_VERSION,2))
        return MF_E_BAD_STARTUP_VERSION;
    InterlockedIncrement(&mf_users);
    return S_OK;
}
HRESULT WINAPI MFShutdown(void)
{
    LONG count;
    do count=InterlockedCompareExchange(&mf_users,0,0);
    while (count && InterlockedCompareExchange(&mf_users,count-1,count)!=count);
    return S_OK;
}
