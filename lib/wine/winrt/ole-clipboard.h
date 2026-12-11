/* The compact OLE clipboard publishes an owned Unicode text snapshot over
 * the same USER clipboard session used by the Win32 edit control. */
static const IID ole_data_id={0x10e,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID ole_format_enum_id={0x103,0,0,{0xc0,0,0,0,0,0,0,0x46}};

HRESULT WINAPI OleInitialize(void *reserved)
{
    if (reserved) return E_INVALIDARG;
    HRESULT status=enter_explicit_apartment(RO_INIT_SINGLETHREADED);
    if (FAILED(status)) return status;
    struct guest_com_context *context=get_guest_context();
    if (!context || context->ole_refs==UINT_MAX) {
        leave_explicit_apartment();
        return E_OUTOFMEMORY;
    }
    return context->ole_refs++ ? S_FALSE : S_OK;
}

void WINAPI OleUninitialize(void)
{
    DWORD slot=context_get_slot(FALSE);
    struct guest_com_context *context=slot==FLS_OUT_OF_INDEXES ? NULL : FlsGetValue(slot);
    if (context && context->ole_refs) {
        --context->ole_refs;
        leave_explicit_apartment();
    }
}

struct ole_clipboard_text {
    IDataObject iface;
    LONG refs;
    SIZE_T bytes;
    BYTE text[1];
};

struct ole_clipboard_formats {
    IEnumFORMATETC iface;
    LONG refs;
    BOOL has_format;
    BOOL after;
};

static FORMATETC unicode_format(void)
{
    return (FORMATETC){.cfFormat=CF_UNICODETEXT,.dwAspect=DVASPECT_CONTENT,.lindex=-1,.tymed=TYMED_HGLOBAL};
}

#define OLE_CLIPBOARD_OBJECT(type,structure,iid) \
static HRESULT WINAPI structure##_query(type *iface,REFIID requested,void **out) \
{ \
    if (!out) return E_POINTER; \
    *out=NULL; \
    if (!requested || (!agile_same_guid(requested,&context_unknown) && !agile_same_guid(requested,&iid))) \
        return E_NOINTERFACE; \
    InterlockedIncrement(&((struct structure *)iface)->refs); \
    *out=iface; \
    return S_OK; \
} \
static ULONG WINAPI structure##_add(type *iface) \
{ return InterlockedIncrement(&((struct structure *)iface)->refs); } \
static ULONG WINAPI structure##_drop(type *iface) \
{ \
    ULONG remaining=InterlockedDecrement(&((struct structure *)iface)->refs); \
    if (!remaining) HeapFree(GetProcessHeap(),0,iface); \
    return remaining; \
}
OLE_CLIPBOARD_OBJECT(IDataObject,ole_clipboard_text,ole_data_id)
OLE_CLIPBOARD_OBJECT(IEnumFORMATETC,ole_clipboard_formats,ole_format_enum_id)
#undef OLE_CLIPBOARD_OBJECT

static HRESULT WINAPI format_next(IEnumFORMATETC *iface,ULONG count,FORMATETC *out,ULONG *fetched)
{
    if ((count && !out) || (count!=1 && !fetched)) return E_POINTER;
    if (fetched) *fetched=0;
    struct ole_clipboard_formats *formats=(void *)iface;
    if (!count) return S_OK;
    if (!formats->has_format || formats->after) return S_FALSE;
    formats->after=TRUE;
    *out=unicode_format();
    if (fetched) *fetched=1;
    return count==1 ? S_OK : S_FALSE;
}
static HRESULT WINAPI format_skip(IEnumFORMATETC *iface,ULONG count)
{
    struct ole_clipboard_formats *formats=(void *)iface;
    if (!count) return S_OK;
    if (!formats->has_format || formats->after) return S_FALSE;
    formats->after=TRUE;
    return count==1 ? S_OK : S_FALSE;
}
static HRESULT WINAPI format_reset(IEnumFORMATETC *iface)
{
    ((struct ole_clipboard_formats *)iface)->after=FALSE;
    return S_OK;
}
static HRESULT WINAPI format_clone(IEnumFORMATETC *,IEnumFORMATETC **);
static const IEnumFORMATETCVtbl formats_vtbl={
    ole_clipboard_formats_query,ole_clipboard_formats_add,ole_clipboard_formats_drop,
    format_next,format_skip,format_reset,format_clone,
};

static HRESULT make_formats(BOOL present,BOOL after,IEnumFORMATETC **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct ole_clipboard_formats *formats=HeapAlloc(GetProcessHeap(),0,sizeof(*formats));
    if (!formats) return E_OUTOFMEMORY;
    formats->iface.lpVtbl=&formats_vtbl;
    formats->refs=1;
    formats->has_format=present;
    formats->after=after;
    *out=&formats->iface;
    return S_OK;
}

static HRESULT WINAPI format_clone(IEnumFORMATETC *iface,IEnumFORMATETC **out)
{
    const struct ole_clipboard_formats *formats=(void *)iface;
    return make_formats(formats->has_format,formats->after,out);
}

static HRESULT WINAPI clipboard_query(IDataObject *iface,FORMATETC *format)
{
    if (!format) return E_INVALIDARG;
    if (format->dwAspect!=DVASPECT_CONTENT) return DV_E_DVASPECT;
    if (format->lindex!=-1) return DV_E_LINDEX;
    if (format->cfFormat!=CF_UNICODETEXT) return DV_E_FORMATETC;
    if (!(format->tymed&TYMED_HGLOBAL)) return DV_E_TYMED;
    return ((struct ole_clipboard_text *)iface)->bytes ? S_OK : DV_E_FORMATETC;
}

static HRESULT WINAPI clipboard_data(IDataObject *iface,FORMATETC *format,STGMEDIUM *medium)
{
    if (!medium) return E_INVALIDARG;
    *medium=(STGMEDIUM){0};
    HRESULT status=clipboard_query(iface,format);
    if (FAILED(status)) return status;
    struct ole_clipboard_text *object=(void *)iface;
    HGLOBAL handle=GlobalAlloc(GMEM_MOVEABLE,object->bytes);
    BYTE *text=handle ? GlobalLock(handle) : NULL;
    if (!text) {
        if (handle) GlobalFree(handle);
        return E_OUTOFMEMORY;
    }
    for (SIZE_T i=0;i<object->bytes;++i) text[i]=object->text[i];
    GlobalUnlock(handle);
    medium->tymed=TYMED_HGLOBAL;
    medium->hGlobal=handle;
    return S_OK;
}

static HRESULT WINAPI clipboard_data_here(IDataObject *iface,FORMATETC *format,STGMEDIUM *medium)
{ return DATA_E_FORMATETC; }
static HRESULT WINAPI clipboard_canonical(IDataObject *iface,FORMATETC *format,FORMATETC *out)
{
    if (!format || !out) return E_INVALIDARG;
    *out=*format;
    out->ptd=NULL;
    return DATA_S_SAMEFORMATETC;
}
static HRESULT WINAPI clipboard_set(IDataObject *iface,FORMATETC *format,STGMEDIUM *medium,BOOL release)
{ return E_ACCESSDENIED; }
static HRESULT WINAPI clipboard_enum(IDataObject *iface,DWORD direction,IEnumFORMATETC **out)
{
    return direction==DATADIR_GET ? make_formats(((struct ole_clipboard_text *)iface)->bytes!=0,FALSE,out) : E_NOTIMPL;
}
static HRESULT WINAPI clipboard_advise(IDataObject *iface,FORMATETC *format,DWORD flags,IAdviseSink *sink,DWORD *connection)
{ return OLE_E_ADVISENOTSUPPORTED; }
static HRESULT WINAPI clipboard_unadvise(IDataObject *iface,DWORD connection)
{ return OLE_E_ADVISENOTSUPPORTED; }
static HRESULT WINAPI clipboard_enum_advise(IDataObject *iface,IEnumSTATDATA **out)
{ return OLE_E_ADVISENOTSUPPORTED; }

static const IDataObjectVtbl clipboard_vtbl={
    ole_clipboard_text_query,ole_clipboard_text_add,ole_clipboard_text_drop,
    clipboard_data,clipboard_data_here,clipboard_query,clipboard_canonical,
    clipboard_set,clipboard_enum,clipboard_advise,clipboard_unadvise,clipboard_enum_advise,
};

HRESULT WINAPI OleGetClipboard(IDataObject **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    DWORD slot=context_get_slot(FALSE);
    const struct guest_com_context *context=slot==FLS_OUT_OF_INDEXES ? NULL : FlsGetValue(slot);
    if (!context || !context->ole_refs) return CO_E_NOTINITIALIZED;
    HMODULE user=GetModuleHandleW(L"user32.dll");
    if (!user) user=LoadLibraryW(L"user32.dll");
    if (!user) return CLIPBRD_E_CANT_OPEN;
    BOOL (WINAPI *open)(HWND)=(void *)GetProcAddress(user,"OpenClipboard");
    BOOL (WINAPI *close)(void)=(void *)GetProcAddress(user,"CloseClipboard");
    HANDLE (WINAPI *get)(UINT)=(void *)GetProcAddress(user,"GetClipboardData");
    if (!open || !close || !get || !open(NULL)) return CLIPBRD_E_CANT_OPEN;
    HRESULT status=S_OK;
    HGLOBAL handle=get(CF_UNICODETEXT);
    SIZE_T bytes=handle ? GlobalSize(handle) : 0;
    const BYTE *text=bytes ? GlobalLock(handle) : NULL;
    if (bytes && !text) status=DV_E_STGMEDIUM;
    else {
        struct ole_clipboard_text *object=HeapAlloc(GetProcessHeap(),0,sizeof(*object)+bytes);
        if (!object) status=E_OUTOFMEMORY;
        else {
            object->iface.lpVtbl=&clipboard_vtbl;
            object->refs=1;
            object->bytes=bytes;
            for (SIZE_T i=0;i<bytes;++i) object->text[i]=text[i];
            *out=&object->iface;
        }
    }
    if (text) GlobalUnlock(handle);
    close();
    return status;
}
