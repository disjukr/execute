/* Agile objects resolve directly. As with local GIT entries, an apartment-bound
 * callback can be resolved in its original apartment without a COM proxy. */
static const IID agile_unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID agile_marker={0x94ea2b94,0xe9cc,0x49e0,{0xc0,0xff,0xee,0x64,0xca,0x8f,0x5b,0x90}};
static const IID agile_id={0xc03f6a43,0x65a4,0x9818,{0x98,0x7e,0xe0,0xb8,0x10,0xd2,0xa6,0xf2}};
static const IID agile_no_marshal={0xecc8691b,0xc1db,0x4dc0,{0x85,0x5e,0x65,0xf6,0xc5,0x51,0xaf,0x49}};

struct agile_reference {
    IAgileReference IAgileReference_iface;
    IUnknown *obj;
    LONG ref;
    UINT64 apartment;
};

static BOOL agile_same_guid(REFIID first,REFIID second)
{
    for (SIZE_T i=0;i<sizeof(*first);++i)
        if (((const BYTE *)first)[i]!=((const BYTE *)second)[i]) return FALSE;
    return TRUE;
}
HRESULT WINAPI RoGetApartmentIdentifier(UINT64 *id);
static HRESULT resolve_local_reference(struct agile_reference *reference,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (reference->apartment) {
        UINT64 current;
        HRESULT hr=RoGetApartmentIdentifier(&current);
        if (FAILED(hr)) return hr;
        if (current!=reference->apartment) return RPC_E_WRONG_THREAD;
    }
    return IUnknown_QueryInterface(reference->obj,iid,out);
}

#undef IsEqualGUID
#define IsEqualGUID agile_same_guid
#define IID_IUnknown agile_unknown
#define IID_IAgileObject agile_marker
#define IID_IAgileReference agile_id
#define free string_free
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#include "wine-agile-reference.inc"
#undef FIXME
#undef TRACE
#undef free
#undef IID_IAgileReference
#undef IID_IAgileObject
#undef IID_IUnknown
#undef IsEqualGUID

HRESULT WINAPI RoGetAgileReference(enum AgileReferenceOptions options,REFIID iid,IUnknown *object,
                                   IAgileReference **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!iid || !object || (options!=AGILEREFERENCE_DEFAULT && options!=AGILEREFERENCE_DELAYEDMARSHAL))
        return E_INVALIDARG;
    if (!effective_apartment_state()) return CO_E_NOTINITIALIZED;
    if (!object_has_interface(object,iid)) return E_NOINTERFACE;
    if (object_has_interface(object,&agile_no_marshal)) return CO_E_NOT_SUPPORTED;
    UINT64 apartment=0;
    if (!object_has_interface(object,&agile_marker)) {
        HRESULT hr=RoGetApartmentIdentifier(&apartment);
        if (FAILED(hr)) return hr;
    }
    struct agile_reference *reference=HeapAlloc(GetProcessHeap(),0,sizeof(*reference));
    if (!reference) return E_OUTOFMEMORY;
    reference->IAgileReference_iface.lpVtbl=&agile_ref_vtbl;
    reference->obj=object;
    reference->apartment=apartment;
    reference->ref=1;
    IUnknown_AddRef(object);
    *out=&reference->IAgileReference_iface;
    return S_OK;
}
