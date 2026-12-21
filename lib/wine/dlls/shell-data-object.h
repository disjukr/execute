/* IDataObject for Shell selections. Keep full binary PIDLs even for items
 * that have no filesystem name. Each successful GetData transfers a new
 * movable global memory allocation to the receiver. */
#include <stdint.h>

static const GUID data_iid={0x10e,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID format_enum_iid={0x103,0,0,{0xc0,0,0,0,0,0,0,0x46}};
UINT RegisterUserAtom(LPCWSTR name);

struct selection_data {
    IDataObject iface;
    LONG refs;
    IDataObject *inner;
    CLIPFORMAT list_format;
    DWORD list_size;
    CIDA *list;
    SIZE_T drop_size;
    DROPFILES *drop;
};

struct selection_formats {
    IEnumFORMATETC iface;
    LONG refs;
    UINT next,count;
    CLIPFORMAT formats[2];
};

static ULONG WINAPI formats_add(IEnumFORMATETC *iface)
{
    return InterlockedIncrement(&CONTAINING_RECORD(iface,struct selection_formats,iface)->refs);
}
static ULONG WINAPI formats_release(IEnumFORMATETC *iface)
{
    struct selection_formats *self=CONTAINING_RECORD(iface,struct selection_formats,iface);
    ULONG refs=InterlockedDecrement(&self->refs);
    if (!refs) HeapFree(GetProcessHeap(),0,self);
    return refs;
}
static HRESULT WINAPI formats_query(IEnumFORMATETC *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (!shell_is_equal_id(iid,&shell_iunknown) && !shell_is_equal_id(iid,&format_enum_iid)) return E_NOINTERFACE;
    *out=iface;
    formats_add(iface);
    return S_OK;
}
static HRESULT WINAPI formats_next(IEnumFORMATETC *iface,ULONG count,FORMATETC *out,ULONG *fetched)
{
    struct selection_formats *self=CONTAINING_RECORD(iface,struct selection_formats,iface);
    if (fetched) *fetched=0;
    if (!out || (count!=1 && !fetched)) return E_POINTER;
    ULONG i=0;
    while (i<count && self->next<self->count) {
        out[i++]=(FORMATETC){self->formats[self->next++],NULL,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    }
    if (fetched) *fetched=i;
    return i==count ? S_OK : S_FALSE;
}
static HRESULT WINAPI formats_skip(IEnumFORMATETC *iface,ULONG count)
{
    struct selection_formats *self=CONTAINING_RECORD(iface,struct selection_formats,iface);
    if (count>self->count-self->next) { self->next=self->count; return S_FALSE; }
    self->next+=count;
    return S_OK;
}
static HRESULT WINAPI formats_reset(IEnumFORMATETC *iface)
{
    CONTAINING_RECORD(iface,struct selection_formats,iface)->next=0;
    return S_OK;
}
static HRESULT WINAPI formats_clone(IEnumFORMATETC *iface,IEnumFORMATETC **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct selection_formats *copy=HeapAlloc(GetProcessHeap(),0,sizeof(*copy));
    if (!copy) return E_OUTOFMEMORY;
    *copy=*CONTAINING_RECORD(iface,struct selection_formats,iface);
    copy->refs=1;
    *out=&copy->iface;
    return S_OK;
}
static IEnumFORMATETCVtbl formats_vtbl={
    formats_query,formats_add,formats_release,formats_next,formats_skip,formats_reset,formats_clone,
};

static struct selection_data *selection(IDataObject *iface)
{
    return CONTAINING_RECORD(iface,struct selection_data,iface);
}
static ULONG WINAPI selection_add(IDataObject *iface)
{
    return InterlockedIncrement(&selection(iface)->refs);
}
static ULONG WINAPI selection_release(IDataObject *iface)
{
    struct selection_data *self=selection(iface);
    ULONG refs=InterlockedDecrement(&self->refs);
    if (!refs) {
        if (self->inner) IDataObject_Release(self->inner);
        if (self->list) HeapFree(GetProcessHeap(),0,self->list);
        if (self->drop) HeapFree(GetProcessHeap(),0,self->drop);
        HeapFree(GetProcessHeap(),0,self);
    }
    return refs;
}
static HRESULT WINAPI selection_query(IDataObject *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (!shell_is_equal_id(iid,&shell_iunknown) && !shell_is_equal_id(iid,&data_iid)) return E_NOINTERFACE;
    *out=iface;
    selection_add(iface);
    return S_OK;
}
static HRESULT selection_supports(struct selection_data *self,FORMATETC *format)
{
    if (!format) return E_POINTER;
    if (!format->cfFormat || (format->cfFormat!=self->list_format &&
        (format->cfFormat!=CF_HDROP || !self->drop))) return DV_E_FORMATETC;
    if (!(format->tymed&TYMED_HGLOBAL)) return DV_E_TYMED;
    if (format->dwAspect!=DVASPECT_CONTENT) return DV_E_DVASPECT;
    if (format->lindex!=-1) return DV_E_LINDEX;
    return S_OK;
}
static HRESULT WINAPI selection_query_data(IDataObject *iface,FORMATETC *format)
{
    struct selection_data *self=selection(iface);
    HRESULT hr=selection_supports(self,format);
    if (hr==DV_E_FORMATETC && self->inner) return IDataObject_QueryGetData(self->inner,format);
    return hr;
}
static HRESULT WINAPI selection_get(IDataObject *iface,FORMATETC *format,STGMEDIUM *medium)
{
    struct selection_data *self=selection(iface);
    if (!medium) return E_POINTER;
    *medium=(STGMEDIUM){0};
    HRESULT hr=selection_supports(self,format);
    if (hr==DV_E_FORMATETC && self->inner) return IDataObject_GetData(self->inner,format,medium);
    if (FAILED(hr)) return hr;
    const BOOL drop=format->cfFormat==CF_HDROP;
    const BYTE *source=drop ? (BYTE *)self->drop : (BYTE *)self->list;
    SIZE_T size=drop ? self->drop_size : self->list_size;
    HGLOBAL block=GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,size);
    if (!block) return E_OUTOFMEMORY;
    BYTE *dst=GlobalLock(block);
    if (!dst) { GlobalFree(block); return E_OUTOFMEMORY; }
    for (SIZE_T i=0;i<size;i++) dst[i]=source[i];
    GlobalUnlock(block);
    medium->tymed=TYMED_HGLOBAL;
    medium->hGlobal=block;
    return S_OK;
}
static HRESULT WINAPI selection_get_here(IDataObject *iface,FORMATETC *format,STGMEDIUM *medium)
{
    IDataObject *inner=selection(iface)->inner;
    return inner ? IDataObject_GetDataHere(inner,format,medium) : E_NOTIMPL;
}
static HRESULT WINAPI selection_canonical(IDataObject *iface,FORMATETC *format,FORMATETC *out)
{
    if (!out || !format) return E_POINTER;
    *out=*format;
    out->ptd=NULL;
    return DATA_S_SAMEFORMATETC;
}
static HRESULT WINAPI selection_set(IDataObject *iface,FORMATETC *format,STGMEDIUM *medium,BOOL release)
{
    IDataObject *inner=selection(iface)->inner;
    return inner ? IDataObject_SetData(inner,format,medium,release) : E_NOTIMPL;
}
static HRESULT WINAPI selection_enum(IDataObject *iface,DWORD direction,IEnumFORMATETC **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct selection_data *self=selection(iface);
    if (direction!=DATADIR_GET)
        return self->inner ? IDataObject_EnumFormatEtc(self->inner,direction,out) : E_NOTIMPL;
    struct selection_formats *e=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*e));
    if (!e) return E_OUTOFMEMORY;
    e->iface.lpVtbl=&formats_vtbl;
    e->refs=1;
    if (self->list_format) e->formats[e->count++]=self->list_format;
    if (self->drop) e->formats[e->count++]=CF_HDROP;
    *out=&e->iface;
    return S_OK;
}
static HRESULT WINAPI selection_advise(IDataObject *iface,FORMATETC *format,DWORD flags,IAdviseSink *sink,DWORD *id)
{
    IDataObject *inner=selection(iface)->inner;
    return inner ? IDataObject_DAdvise(inner,format,flags,sink,id) : OLE_E_ADVISENOTSUPPORTED;
}
static HRESULT WINAPI selection_unadvise(IDataObject *iface,DWORD id)
{
    IDataObject *inner=selection(iface)->inner;
    return inner ? IDataObject_DUnadvise(inner,id) : OLE_E_ADVISENOTSUPPORTED;
}
static HRESULT WINAPI selection_advise_enum(IDataObject *iface,IEnumSTATDATA **out)
{
    IDataObject *inner=selection(iface)->inner;
    return inner ? IDataObject_EnumDAdvise(inner,out) : OLE_E_ADVISENOTSUPPORTED;
}
static IDataObjectVtbl selection_vtbl={
    selection_query,selection_add,selection_release,selection_get,selection_get_here,selection_query_data,
    selection_canonical,selection_set,selection_enum,selection_advise,selection_unadvise,selection_advise_enum,
};

/* CIDA offsets are 32-bit even for 64-bit clients. Offsets and lengths
 * come from the same private copy, never retained caller pointers. */
static HRESULT selection_build(struct selection_data *self,PCIDLIST_ABSOLUTE parent,UINT count,
                               PCUITEMID_CHILD_ARRAY children)
{
    static const USHORT desktop=0;
    if (!parent) parent=(PCIDLIST_ABSOLUTE)&desktop;
    if (!count || !children || count>UINT_MAX/sizeof(UINT)-2) return E_INVALIDARG;
    UINT start=(count+2)*sizeof(UINT), total=start;
    for (UINT i=0;i<=count;i++) {
        const void *pidl=i ? (const void *)children[i-1] : (const void *)parent;
        UINT size=pidl ? ILGetSize(pidl) : 0;
        if (!size || size>UINT_MAX-total) return E_INVALIDARG;
        total+=size;
    }
    CIDA *list=self->list=HeapAlloc(GetProcessHeap(),0,total);
    if (!list) return E_OUTOFMEMORY;
    self->list_size=total;
    self->list_format=RegisterUserAtom(L"Shell IDList Array");
    list->cidl=count;
    for (UINT i=0;i<=count;i++) {
        const BYTE *source=i ? (const BYTE *)children[i-1] : (const BYTE *)parent;
        UINT size=ILGetSize((PCUIDLIST_RELATIVE)source);
        if (!size || size>total-start) return E_INVALIDARG;
        list->aoffset[i]=start;
        for (UINT n=0;n<size;n++) ((BYTE *)list)[start++]=source[n];
    }
    if (start!=total) return E_INVALIDARG;
    /* Build the optional filesystem representation from the snapshot. */
    SIZE_T capacity=sizeof(DROPFILES)+sizeof(WCHAR), used=sizeof(DROPFILES);
    DROPFILES *drop=self->drop=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,capacity);
    if (!drop) return E_OUTOFMEMORY;
    drop->pFiles=sizeof(*drop);
    drop->fWide=TRUE;
    for (UINT i=0;i<count;i++) {
        PIDLIST_ABSOLUTE id=ILCombine((PCIDLIST_ABSOLUTE)((BYTE *)list+list->aoffset[0]),
            (PCUIDLIST_RELATIVE)((BYTE *)list+list->aoffset[i+1]));
        if (!id) return E_OUTOFMEMORY;
        WCHAR path[MAX_PATH];
        BOOL named=SHGetPathFromIDListW(id,path);
        ILFree(id);
        if (!named) {
            HeapFree(GetProcessHeap(),0,drop);
            self->drop=NULL;
            return S_OK;
        }
        SIZE_T bytes=(shell_strlen(path)+1)*sizeof(WCHAR);
        if (used>SIZE_MAX-bytes-sizeof(WCHAR)) return E_OUTOFMEMORY;
        SIZE_T required=used+bytes+sizeof(WCHAR);
        if (required>capacity) {
            capacity=capacity<=SIZE_MAX/2 && required<capacity*2 ? capacity*2 : required;
            drop=HeapReAlloc(GetProcessHeap(),0,self->drop,capacity);
            if (!drop) return E_OUTOFMEMORY;
            self->drop=drop;
        }
        shell_strcpy((WCHAR *)((BYTE *)drop+used),path);
        used+=bytes;
    }
    *(WCHAR *)((BYTE *)drop+used)=0;
    self->drop_size=used+sizeof(WCHAR);
    return S_OK;
}

HRESULT WINAPI SHCreateDataObject(PCIDLIST_ABSOLUTE parent,UINT count,PCUITEMID_CHILD_ARRAY children,
                                  IDataObject *inner,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct selection_data *self=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*self));
    if (!self) return E_OUTOFMEMORY;
    self->iface.lpVtbl=&selection_vtbl;
    self->refs=1;
    if ((self->inner=inner)) IDataObject_AddRef(inner);
    HRESULT hr=selection_build(self,parent,count,children);
    if (SUCCEEDED(hr)) hr=selection_query(&self->iface,iid,out);
    selection_release(&self->iface);
    return hr;
}
