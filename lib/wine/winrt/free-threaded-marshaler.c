/* Wine's in-process IMarshal implementation. Standard RPC marshaling requires
 * the apartment channel and proxy manager paths. */
#define _OLE32_
#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#include <windows.h>
#include <objbase.h>

/* From the pinned Wine libs/uuid/uuid.c. */
DEFINE_GUID(CLSID_InProcFreeMarshaler,0x0000033a,0,0,0xc0,0,0,0,0,0,0,0x46);
DEFINE_GUID(CLSID_StdMarshal,0x00000017,0,0,0xc0,0,0,0,0,0,0,0x46);

static BOOL same_iid(REFIID a, REFIID b)
{
    for (SIZE_T i = 0; i < sizeof(*a); i++)
        if (((const BYTE *)a)[i] != ((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}

#undef IsEqualIID
#define IsEqualIID same_iid
#define malloc(size) HeapAlloc(GetProcessHeap(), 0, (size))
#define free(ptr) HeapFree(GetProcessHeap(), 0, (ptr))
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)

/* The Wine wire shape stays 28 bytes. Resolve its in-process reference
 * through a live token, so a truncated, copied or replayed stream cannot
 * accidentally call through a stale IUnknown pointer. */
struct ft_record {
    struct ft_record *next;
    UINT64 token;
    IUnknown *object;
    DWORD flags;
    LONG refs;
};
static RTL_CRITICAL_SECTION ft_lock={.LockCount=-1};
static struct ft_record *ft_records;
static LONG64 ft_next;

static void ft_drop(struct ft_record *record)
{
    if (!InterlockedDecrement(&record->refs)) {
        IUnknown_Release(record->object);
        free(record);
    }
}

static struct ft_record *ft_lookup(UINT64 token,DWORD flags,BOOL remove)
{
    EnterCriticalSection(&ft_lock);
    struct ft_record **link=&ft_records;
    while (*link && (*link)->token!=token) link=&(*link)->next;
    struct ft_record *found=*link;
    if (found && found->flags==flags) {
        if (remove) *link=found->next;
        else InterlockedIncrement(&found->refs);
    } else found=NULL;
    LeaveCriticalSection(&ft_lock);
    return found;
}

static BOOL ft_write(IStream *stream,const void *data,ULONG size)
{
    ULONG written=0;
    return IStream_Write(stream,data,size,&written)==S_OK && written==size;
}

static BOOL ft_read(IStream *stream,void *data,ULONG size)
{
    ULONG read=0;
    return IStream_Read(stream,data,size,&read)==S_OK && read==size;
}

static HRESULT ft_marshal_payload(IStream *stream,REFIID iid,void *object,DWORD context,DWORD flags)
{
    if (!stream || !iid || !object) return E_INVALIDARG;
    if ((context!=MSHCTX_INPROC && context!=MSHCTX_CROSSCTX) ||
        (flags&~(MSHLFLAGS_TABLESTRONG|MSHLFLAGS_NOPING))) return E_NOTIMPL;
    struct ft_record *record=malloc(sizeof(*record));
    if (!record) return E_OUTOFMEMORY;
    record->object=NULL;
    HRESULT status=IUnknown_QueryInterface((IUnknown *)object,iid,(void **)&record->object);
    if (status!=S_OK || !record->object) {
        free(record);
        return FAILED(status) ? status : E_UNEXPECTED;
    }
    const UINT64 token=InterlockedIncrement64(&ft_next);
    if (!token) {
        IUnknown_Release(record->object);
        free(record);
        return E_OUTOFMEMORY;
    }
    record->token=token;
    record->flags=flags;
    record->refs=1;
    EnterCriticalSection(&ft_lock);
    record->next=ft_records;
    ft_records=record;
    LeaveCriticalSection(&ft_lock);

    const GUID reserved={0};
    if (ft_write(stream,&flags,sizeof(flags)) && ft_write(stream,&token,sizeof(token)) &&
        ft_write(stream,&reserved,sizeof(reserved))) return S_OK;
    record=ft_lookup(token,flags,TRUE);
    if (record) ft_drop(record);
    return STG_E_MEDIUMFULL;
}

static HRESULT ft_read_payload(IStream *stream,REFIID iid,void **out,BOOL release_only)
{
    if (!stream || (!release_only && (!iid || !out))) return E_INVALIDARG;
    if (out) *out=NULL;
    DWORD flags;
    UINT64 token;
    GUID reserved;
    if (!ft_read(stream,&flags,sizeof(flags)) || !ft_read(stream,&token,sizeof(token)) ||
        !ft_read(stream,&reserved,sizeof(reserved))) return STG_E_READFAULT;
    static const GUID empty={0};
    if (!token || !same_iid(&reserved,&empty)) return RPC_E_INVALID_OBJREF;
    struct ft_record *record=ft_lookup(token,flags,release_only || !(flags&MSHLFLAGS_TABLESTRONG));
    if (!record) return RPC_E_INVALID_OBJREF;
    HRESULT status=release_only ? S_OK : IUnknown_QueryInterface(record->object,iid,out);
    ft_drop(record);
    return status;
}

#include "wine-free-threaded-marshaler.inc"
