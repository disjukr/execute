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
    InterlockedIncrement(&clone->backing->refcount);
    *out = &clone->stream.IStream_iface;
    return S_OK;
}

static const IStreamVtbl shared_stream_vtable =
{
    shstream_QueryInterface,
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
    stream->stream.IStream_iface.lpVtbl = &shared_stream_vtable;
    stream->stream.refcount = 1;
    stream->stream.u.mem.buffer = data;
    stream->stream.u.mem.length = length;
    stream->stream.u.mem.position = 0;
    *out = &stream->stream.IStream_iface;
    return S_OK;
}
