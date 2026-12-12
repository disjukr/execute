/* Wine combase/marshal.c custom references and guest-local standard table
 * references. Cross-apartment standard proxies require an RPC transport. */
#define _OLE32_
#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#include <windows.h>
#include <objbase.h>
#include <roapi.h>
#include <stddef.h>

static const CLSID free_threaded_clsid={0x33a,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const CLSID standard_clsid={0x17,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID agile_iid={0x94ea2b94,0xe9cc,0x49e0,{0xc0,0xff,0xee,0x64,0xca,0x8f,0x5b,0x90}};
static const IID default_iid={0};

struct objref_prefix { DWORD signature,flags; IID iid; };
struct objref_custom { CLSID clsid; DWORD extension,size; };
struct custom_object_reference { struct objref_prefix prefix; struct objref_custom custom; };
_Static_assert(sizeof(struct objref_prefix)==24 && sizeof(struct custom_object_reference)==48,"OR_CUSTOM layout");

static BOOL same_iid(REFIID a,REFIID b)
{
    for (SIZE_T i=0;i<sizeof(*a);i++)
        if (((const BYTE *)a)[i]!=((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}

static HRESULT create_local_marshaler(IMarshal **marshal)
{
    IUnknown *unknown;
    HRESULT status=CoCreateFreeThreadedMarshaler(NULL,&unknown);
    if (SUCCEEDED(status)) {
        status=IUnknown_QueryInterface(unknown,&IID_IMarshal,(void **)marshal);
        IUnknown_Release(unknown);
    }
    return status;
}

static HRESULT prepare_custom_marshal(REFIID iid,IUnknown *object,DWORD context,void *reserved,
                                      DWORD flags,IMarshal **out,struct custom_object_reference *reference)
{
    if (!iid || !object) return E_INVALIDARG;
    IMarshal *marshal=NULL;
    HRESULT status=IUnknown_QueryInterface(object,&IID_IMarshal,(void **)&marshal);
    if (status!=S_OK && (context==MSHCTX_INPROC || context==MSHCTX_CROSSCTX)) {
        IUnknown *agile=NULL;
        status=IUnknown_QueryInterface(object,&agile_iid,(void **)&agile);
        if (status==S_OK) {
            IUnknown_Release(agile);
            status=create_local_marshaler(&marshal);
        }
    }
    if (status!=S_OK) return status==E_NOINTERFACE ? E_NOTIMPL : status;
    if (!marshal) return E_UNEXPECTED;

    struct custom_object_reference header={.prefix={0x574f454d,4,*iid}};
    status=IMarshal_GetUnmarshalClass(marshal,iid,object,context,reserved,flags,&header.custom.clsid);
    if (status==S_OK && same_iid(&header.custom.clsid,&standard_clsid)) status=E_NOTIMPL;
    if (status==S_OK) status=IMarshal_GetMarshalSizeMax(marshal,iid,object,context,reserved,flags,&header.custom.size);
    if (status!=S_OK) {
        IMarshal_Release(marshal);
        return status;
    }
    *reference=header;
    *out=marshal;
    return S_OK;
}

/* Standard table references for local view services. No network bindings
 * or proxy manager: only resolve live IPIDs in the exporting apartment. */
struct local_reference {
    struct objref_prefix prefix;
    DWORD flags,public_refs;
    UINT64 oxid,oid;
    GUID ipid;
    WORD entries,security_offset;
};
#define LOCAL_SIZE (offsetof(struct local_reference,security_offset)+sizeof(WORD))
_Static_assert(LOCAL_SIZE==68,"OR_STANDARD with empty bindings");
struct local_entry {
    struct local_entry *next;
    struct local_reference ref;
    IUnknown *object;
    LONG refs;
};
static RTL_CRITICAL_SECTION local_lock={.LockCount=-1};
static struct local_entry *local_entries;
static LONG64 next_oid;

static void drop_local(struct local_entry *entry)
{
    if (!InterlockedDecrement(&entry->refs)) {
        IUnknown_Release(entry->object);
        HeapFree(GetProcessHeap(),0,entry);
    }
}

static HRESULT marshal_local(IStream *stream,REFIID iid,IUnknown *object)
{
    struct local_reference ref={.prefix={0x574f454d,1,*iid}};
    HRESULT status=RoGetApartmentIdentifier(&ref.oxid);
    if (FAILED(status)) return status;
    status=CoCreateGuid(&ref.ipid);
    if (FAILED(status)) return status;
    ref.oid=InterlockedIncrement64(&next_oid);
    struct local_entry *entry=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*entry));
    if (!entry) return E_OUTOFMEMORY;
    status=IUnknown_QueryInterface(object,iid,(void **)&entry->object);
    if (status!=S_OK || !entry->object) {
        HeapFree(GetProcessHeap(),0,entry);
        return FAILED(status) ? status : E_UNEXPECTED;
    }
    entry->ref=ref;
    entry->refs=1;
    ULONG written=0;
    status=IStream_Write(stream,&ref,LOCAL_SIZE,&written);
    if (status!=S_OK || written!=LOCAL_SIZE) {
        drop_local(entry);
        return FAILED(status) ? status : STG_E_MEDIUMFULL;
    }
    EnterCriticalSection(&local_lock);
    entry->next=local_entries;
    local_entries=entry;
    LeaveCriticalSection(&local_lock);
    return S_OK;
}

static HRESULT resolve_local(IStream *stream,struct objref_prefix prefix,void **out)
{
    struct local_reference ref={.prefix=prefix};
    ULONG read=0;
    ULONG size=LOCAL_SIZE-sizeof(prefix);
    if (IStream_Read(stream,&ref.flags,size,&read)!=S_OK || read!=size) return STG_E_READFAULT;
    if (ref.flags || ref.public_refs || ref.entries || ref.security_offset) return E_NOTIMPL;
    UINT64 apartment;
    HRESULT status=RoGetApartmentIdentifier(&apartment);
    if (FAILED(status)) return status;
    if (ref.oxid!=apartment) return RPC_E_WRONG_THREAD;
    EnterCriticalSection(&local_lock);
    struct local_entry **link=&local_entries;
    while (*link && (*link)->ref.oid!=ref.oid) link=&(*link)->next;
    struct local_entry *entry=*link;
    if (!entry || entry->ref.oxid!=ref.oxid || !same_iid(&entry->ref.ipid,&ref.ipid) ||
        !same_iid(&entry->ref.prefix.iid,&prefix.iid)) {
        LeaveCriticalSection(&local_lock);
        return RPC_E_INVALID_OBJREF;
    }
    if (out) InterlockedIncrement(&entry->refs);
    else *link=entry->next;
    LeaveCriticalSection(&local_lock);
    status=out ? IUnknown_QueryInterface(entry->object,&prefix.iid,out) : S_OK;
    drop_local(entry);
    return status;
}

HRESULT WINAPI CoGetMarshalSizeMax(ULONG *size,REFIID iid,IUnknown *object,DWORD context,void *reserved,DWORD flags)
{
    if (!size) return E_POINTER;
    struct custom_object_reference header;
    IMarshal *marshal;
    HRESULT status=prepare_custom_marshal(iid,object,context,reserved,flags,&marshal,&header);
    if (status==E_NOTIMPL && context==MSHCTX_LOCAL && flags==MSHLFLAGS_TABLESTRONG && !reserved) {
        *size=LOCAL_SIZE;
        return S_OK;
    }
    if (status!=S_OK) return status;
    IMarshal_Release(marshal);
    if (header.custom.size>0xffffffffu-sizeof(header)) return E_OUTOFMEMORY;
    *size=sizeof(header)+header.custom.size;
    return S_OK;
}

HRESULT WINAPI CoMarshalInterface(IStream *stream,REFIID iid,IUnknown *object,DWORD context,void *reserved,DWORD flags)
{
    if (!stream || !iid || !object) return E_INVALIDARG;
    struct custom_object_reference header;
    IMarshal *marshal;
    HRESULT status=prepare_custom_marshal(iid,object,context,reserved,flags,&marshal,&header);
    if (status==E_NOTIMPL && context==MSHCTX_LOCAL && flags==MSHLFLAGS_TABLESTRONG && !reserved)
        return marshal_local(stream,iid,object);
    if (status!=S_OK) return status;
    {
        ULONG written=0;
        status=IStream_Write(stream,&header,sizeof(header),&written);
        if (SUCCEEDED(status) && written!=sizeof(header)) status=STG_E_MEDIUMFULL;
    }
    if (status==S_OK) status=IMarshal_MarshalInterface(marshal,stream,iid,object,context,reserved,flags);
    IMarshal_Release(marshal);
    return status;
}

static HRESULT unmarshaler_from_stream(IStream *stream,IMarshal **marshal,IID *iid,void **local)
{
    struct objref_prefix prefix;
    ULONG read=0;
    if (IStream_Read(stream,&prefix,sizeof(prefix),&read)!=S_OK || read!=sizeof(prefix)) return STG_E_READFAULT;
    if (prefix.signature!=0x574f454d) return RPC_E_INVALID_OBJREF;
    if (prefix.flags==1) {
        if (iid) *iid=prefix.iid;
        return resolve_local(stream,prefix,local);
    }
    if (prefix.flags==2) return E_NOTIMPL;
    if (prefix.flags!=4) return RPC_E_INVALID_OBJREF;
    struct objref_custom custom;
    if (IStream_Read(stream,&custom,sizeof(custom),&read)!=S_OK || read!=sizeof(custom)) return STG_E_READFAULT;
    if (custom.extension) return E_NOTIMPL;
    if (iid) *iid=prefix.iid;
    return same_iid(&custom.clsid,&free_threaded_clsid) ? create_local_marshaler(marshal) :
        CoCreateInstance(&custom.clsid,NULL,CLSCTX_INPROC_SERVER,&IID_IMarshal,(void **)marshal);
}

HRESULT WINAPI CoReleaseMarshalData(IStream *stream)
{
    if (!stream) return E_INVALIDARG;
    IMarshal *marshal=NULL;
    HRESULT status=unmarshaler_from_stream(stream,&marshal,NULL,NULL);
    if (status!=S_OK || !marshal) return status;
    status=IMarshal_ReleaseMarshalData(marshal,stream);
    IMarshal_Release(marshal);
    return status;
}

HRESULT WINAPI CoUnmarshalInterface(IStream *stream,REFIID requested,void **out)
{
    if (!stream || !requested || !out) return E_INVALIDARG;
    *out=NULL;
    IMarshal *marshal=NULL;
    IID iid;
    IUnknown *object=NULL;
    HRESULT status=unmarshaler_from_stream(stream,&marshal,&iid,(void **)&object);
    if (status!=S_OK) return status;
    if (marshal) {
        status=IMarshal_UnmarshalInterface(marshal,stream,&iid,(void **)&object);
        IMarshal_Release(marshal);
    }
    if (status!=S_OK) return status;
    if (!object) return E_UNEXPECTED;
    if (same_iid(requested,&default_iid) || same_iid(requested,&iid)) {
        *out=object;
        return S_OK;
    }
    status=IUnknown_QueryInterface(object,requested,out);
    IUnknown_Release(object);
    return status;
}

#define TRACE(...) ((void)0)
#include "wine-marshal-stream.inc"
