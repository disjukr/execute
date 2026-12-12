/* SPDX-License-Identifier: LGPL-2.1-or-later */

/* SHCORE #270 consumes a private shared-buffer interface. Its first method
 * after IUnknown returns a pointer valid for the lifetime of the interface. */
typedef struct shared_buffer shared_buffer;
struct shared_buffer_vtable
{
    HRESULT (WINAPI *QueryInterface)(shared_buffer *, REFIID, void **);
    ULONG (WINAPI *AddRef)(shared_buffer *);
    ULONG (WINAPI *Release)(shared_buffer *);
    HRESULT (WINAPI *GetBuffer)(shared_buffer *, BYTE **);
};

struct shared_buffer
{
    const struct shared_buffer_vtable *lpVtbl;
};

struct shared_stream_backing
{
    LONG refcount;
    shared_buffer *owner;
};

struct shared_stream
{
    struct shstream stream;
    struct shared_stream_backing *backing;
    IUnknown buffer_view;
};

static ULONG WINAPI shared_stream_release(IStream *iface)
{
    struct shared_stream *stream = (struct shared_stream *)impl_from_IStream(iface);
    ULONG count = InterlockedDecrement(&stream->stream.refcount);
    if (!count)
    {
        struct shared_stream_backing *backing = stream->backing;
        free(stream);
        if (!InterlockedDecrement(&backing->refcount))
        {
            backing->owner->lpVtbl->Release(backing->owner);
            free(backing);
        }
    }
    return count;
}

static HRESULT WINAPI shared_stream_write(IStream *iface, const void *buffer, ULONG size, ULONG *written)
{
    if (written) *written = 0;
    return STG_E_ACCESSDENIED;
}

static HRESULT WINAPI shared_stream_set_size(IStream *iface, ULARGE_INTEGER size)
{
    return STG_E_ACCESSDENIED;
}

static HRESULT WINAPI shared_stream_commit(IStream *iface, DWORD flags)
{
    return S_OK;
}

static HRESULT WINAPI shared_stream_stat(IStream *iface, STATSTG *stat, DWORD flags)
{
    HRESULT hr;
    if (!stat) return E_POINTER;
    hr = memstream_Stat(iface, stat, flags);
    stat->grfMode = STGM_READ;
    return hr;
}

static HRESULT WINAPI shared_stream_clone(IStream *iface, IStream **out)
{
    const struct shared_stream *stream = (const struct shared_stream *)impl_from_IStream(iface);
    struct shared_stream *clone;

    if (!out) return E_POINTER;
    *out = NULL;
    if (!(clone = malloc(sizeof(*clone)))) return E_OUTOFMEMORY;
    clone->stream.IStream_iface.lpVtbl = stream->stream.IStream_iface.lpVtbl;
    clone->stream.refcount = 1;
    clone->stream.u.mem.buffer = stream->stream.u.mem.buffer;
    clone->stream.u.mem.length = stream->stream.u.mem.length;
    clone->stream.u.mem.position = stream->stream.u.mem.position;
    clone->backing = stream->backing;
    clone->buffer_view.lpVtbl = stream->buffer_view.lpVtbl;
    InterlockedIncrement(&clone->backing->refcount);
    *out = &clone->stream.IStream_iface;
    return S_OK;
}

/* Windows.UI.Xaml consumes compiled markup through this read-only view.
 * Each clone owns its interface identity while sharing the buffer lifetime. */
static HRESULT WINAPI shared_query(IStream *iface,REFIID iid,void **out)
{
    static const IID buffer_iid={0xed3071e9,0xf556,0x4c46,{0x92,0x94,0x66,0x40,0xc8,0xc7,0x52,0x81}};
    if (!out || !iid) return E_POINTER;
    if (memcmp(iid,&buffer_iid,sizeof(*iid))) return shstream_QueryInterface(iface,iid,out);
    struct shared_stream *stream=(struct shared_stream *)impl_from_IStream(iface);
    *out=&stream->buffer_view;
    shstream_AddRef(iface);
    return S_OK;
}
static IStream *view_stream(IUnknown *view)
{
    return &CONTAINING_RECORD(view,struct shared_stream,buffer_view)->stream.IStream_iface;
}
static HRESULT WINAPI buffer_query(IUnknown *view,REFIID iid,void **out)
{
    return shared_query(view_stream(view),iid,out);
}
static ULONG WINAPI buffer_add(IUnknown *view) { return shstream_AddRef(view_stream(view)); }
static ULONG WINAPI buffer_release(IUnknown *view) { return shared_stream_release(view_stream(view)); }
static HRESULT WINAPI buffer_data(IUnknown *view,UINT *length,BYTE **data)
{
    if (!length || !data) return E_POINTER;
    struct shstream *stream=impl_from_IStream(view_stream(view));
    *length=stream->u.mem.length;
    *data=stream->u.mem.buffer;
    return S_OK;
}
static const struct {
    IUnknownVtbl base;
    HRESULT (WINAPI *data)(IUnknown *,UINT *,BYTE **);
} buffer_methods={{buffer_query,buffer_add,buffer_release},buffer_data};

static const IStreamVtbl shared_stream_vtable =
{
    shared_query,
    shstream_AddRef,
    shared_stream_release,
    memstream_Read,
    shared_stream_write,
    memstream_Seek,
    shared_stream_set_size,
    shstream_CopyTo,
    shared_stream_commit,
    shstream_Revert,
    shstream_LockRegion,
    shstream_UnlockRegion,
    shared_stream_stat,
    shared_stream_clone,
};

HRESULT WINAPI SHCreateMemoryStreamOnSharedBuffer(shared_buffer *owner, UINT length, IStream **out)
{
    struct shared_stream *stream;
    struct shared_stream_backing *backing;
    BYTE *data = NULL;
    HRESULT hr;

    if (!out) return E_POINTER;
    *out = NULL;
    if (!owner) return E_POINTER;
    if (!(stream = malloc(sizeof(*stream)))) return E_OUTOFMEMORY;
    if (!(backing = malloc(sizeof(*backing))))
    {
        free(stream);
        return E_OUTOFMEMORY;
    }

    hr = owner->lpVtbl->GetBuffer(owner, &data);
    if (FAILED(hr) || (!data && length))
    {
        free(backing);
        free(stream);
        return FAILED(hr) ? hr : E_POINTER;
    }
    owner->lpVtbl->AddRef(owner);
    backing->owner = owner;
    backing->refcount = 1;
    stream->backing = backing;
    stream->buffer_view.lpVtbl = &buffer_methods.base;
    stream->stream.IStream_iface.lpVtbl = &shared_stream_vtable;
    stream->stream.refcount = 1;
    stream->stream.u.mem.buffer = data;
    stream->stream.u.mem.length = length;
    stream->stream.u.mem.position = 0;
    *out = &stream->stream.IStream_iface;
    return S_OK;
}
