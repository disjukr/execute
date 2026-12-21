/* Media Foundation helpers from Wine. SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define TRACE(...) ((void)0)
#ifdef __i386__
/* The PE32 compiler emits helper calls for 64-bit frame durations. */
#include "udivmoddi4.c"
#include "udivdi3.c"
#include "umoddi3.c"
#endif
#include "wine-mf-timing.inc"
#ifndef __i386__
#include "mfplat-media.inc"
#endif

/* One allocation for the COM object and its aligned bytes. A subrange
 * holds its source instead, with an independent current length. */
struct buffer
{
    IMFMediaBuffer IMFMediaBuffer_iface;
    LONG refcount;
    _Atomic DWORD current_length;
    DWORD max_length;
    BYTE *data;
    IMFMediaBuffer *source;
    DWORD offset;
};

static struct buffer *impl_from_IMFMediaBuffer(IMFMediaBuffer *iface)
{
    return CONTAINING_RECORD(iface,struct buffer,IMFMediaBuffer_iface);
}

static HRESULT create_1d_buffer(DWORD,DWORD,IMFMediaBuffer **);
#undef IsEqualIID
#define IsEqualIID InlineIsEqualGUID
#define WARN(...) ((void)0)
#include "wine-mf-buffer.inc"

static ULONG WINAPI memory_buffer_Release(IMFMediaBuffer *iface)
{
    struct buffer *buffer=impl_from_IMFMediaBuffer(iface);
    ULONG count=InterlockedDecrement(&buffer->refcount);
    if (!count)
    {
        if (buffer->source) IMFMediaBuffer_Release(buffer->source);
        HeapFree(GetProcessHeap(),0,buffer);
    }
    return count;
}

static HRESULT WINAPI view_Lock(IMFMediaBuffer *iface, BYTE **data, DWORD *maximum, DWORD *length)
{
    struct buffer *buffer=impl_from_IMFMediaBuffer(iface);
    DWORD capacity;
    BYTE *bytes;
    HRESULT hr;

    if (!data) return E_INVALIDARG;
    if (FAILED(hr=IMFMediaBuffer_Lock(buffer->source,&bytes,&capacity,NULL))) return hr;
    /* Custom buffers may change their backing allocation between locks. */
    if (!bytes || buffer->offset>capacity || buffer->max_length>capacity-buffer->offset)
    {
        IMFMediaBuffer_Unlock(buffer->source);
        return E_INVALIDARG;
    }
    *data=bytes+buffer->offset;
    if (maximum) *maximum=buffer->max_length;
    if (length) *length=buffer->current_length;
    return S_OK;
}

static HRESULT WINAPI view_Unlock(IMFMediaBuffer *iface)
{
    struct buffer *buffer=impl_from_IMFMediaBuffer(iface);
    return IMFMediaBuffer_Unlock(buffer->source);
}

static const IMFMediaBufferVtbl memory_vtbl={
    memory_buffer_QueryInterface,memory_buffer_AddRef,memory_buffer_Release,
    memory_buffer_Lock,memory_buffer_Unlock,memory_buffer_GetCurrentLength,
    memory_buffer_SetCurrentLength,memory_buffer_GetMaxLength,
};
static const IMFMediaBufferVtbl view_vtbl={
    memory_buffer_QueryInterface,memory_buffer_AddRef,memory_buffer_Release,
    view_Lock,view_Unlock,memory_buffer_GetCurrentLength,
    memory_buffer_SetCurrentLength,memory_buffer_GetMaxLength,
};

static HRESULT create_1d_buffer(DWORD maximum, DWORD alignment, IMFMediaBuffer **out)
{
    struct buffer *buffer;
    SIZE_T mask=MF_16_BYTE_ALIGNMENT;
    if (!out) return E_POINTER;
    *out=NULL;
    /* MF alignment constants are masks. Round up as in Wine's
     * memory_buffer_init, keeping the size arithmetic in range. */
    while (mask<alignment) mask=(mask<<1)|1;
    if (mask>MAXDWORD-sizeof(*buffer) || maximum>MAXDWORD-sizeof(*buffer)-mask)
        return E_OUTOFMEMORY;
    if (!(buffer=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*buffer)+mask+maximum)))
        return E_OUTOFMEMORY;
    buffer->IMFMediaBuffer_iface.lpVtbl=&memory_vtbl;
    buffer->refcount=1;
    buffer->max_length=maximum;
    buffer->data=(BYTE *)(((ULONG_PTR)(buffer+1)+mask)&~mask);
    *out=&buffer->IMFMediaBuffer_iface;
    return S_OK;
}

HRESULT WINAPI MFCreateMediaBufferWrapper(IMFMediaBuffer *source, DWORD offset, DWORD length,
                                         IMFMediaBuffer **out)
{
    struct buffer *buffer;
    HRESULT hr;
    DWORD current;

    if (!out) return E_POINTER;
    *out=NULL;
    if (!source) return E_INVALIDARG;
    if (FAILED(hr=IMFMediaBuffer_GetCurrentLength(source,&current))) return hr;
    if (offset>current || length>current-offset) return E_INVALIDARG;
    if (!(buffer=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*buffer))))
        return E_OUTOFMEMORY;
    IMFMediaBuffer_AddRef(source);
    buffer->IMFMediaBuffer_iface.lpVtbl=&view_vtbl;
    buffer->refcount=1;
    buffer->source=source;
    buffer->offset=offset;
    buffer->max_length=length;
    buffer->current_length=length;
    *out=&buffer->IMFMediaBuffer_iface;
    return S_OK;
}
