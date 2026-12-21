/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Enumerate active networks described by the guest's adapter provider.
 * Each lookup owns a snapshot. Name, comment and blob pointers in each
 * result are relative to the caller's buffer, never to this snapshot. */
#include "network-adapters.h"

struct nla_lookup {
    struct nla_lookup *next;
    struct adapter_list adapters;
    DWORD flags, index;
    BOOL pending;
};
static struct nla_lookup *lookups;

static void free_nla(struct nla_lookup *entry)
{
    HeapFree(GetProcessHeap(),0,entry->adapters.data);
    HeapFree(GetProcessHeap(),0,entry);
}

static int begin_nla(DWORD space,const GUID *provider,const GUID *service,DWORD flags,HANDLE *lookup)
{
    static const GUID nla_service=NLA_SERVICE_CLASS_GUID;
    if (!resolver_available()) return fail(WSANOTINITIALISED);
    if ((space!=NS_NLA && !(space==NS_ALL && provider)) ||
        (provider && !same_provider(provider,&nla_provider)) ||
        (service && !same_provider(service,&nla_service))) return fail(WSASERVICE_NOT_FOUND);
    if (flags&LUP_CONTAINERS) return fail(WSANO_DATA);

    struct nla_lookup *entry=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*entry));
    if (!entry) return fail(WSA_NOT_ENOUGH_MEMORY);
    // The provider may wait for I/O. Keep the process socket lock available
    // to other callers while it prepares this private snapshot.
    DWORD status=read_adapters(&entry->adapters,NET_ADAPTERS);
    if (status && status!=ERROR_NO_DATA) {
        free_nla(entry);
        return fail(status==ERROR_NOT_ENOUGH_MEMORY ? WSA_NOT_ENOUGH_MEMORY : WSASYSNOTREADY);
    }
    entry->flags=flags;
    EnterCriticalSection(&socket_cs);
    if (!num_startup) {
        LeaveCriticalSection(&socket_cs);
        free_nla(entry);
        return fail(WSANOTINITIALISED);
    }
    entry->next=lookups;
    *lookup=lookups=entry;
    LeaveCriticalSection(&socket_cs);
    return 0;
}

int WINAPI WSALookupServiceBeginW(WSAQUERYSETW *query,DWORD flags,HANDLE *lookup)
{
    if (!query || !lookup || query->dwSize<sizeof(*query)) return fail(WSAEFAULT);
    return begin_nla(query->dwNameSpace,query->lpNSProviderId,query->lpServiceClassId,flags,lookup);
}

int WINAPI WSALookupServiceBeginA(WSAQUERYSETA *query,DWORD flags,HANDLE *lookup)
{
    if (!query || !lookup || query->dwSize<sizeof(*query)) return fail(WSAEFAULT);
    return begin_nla(query->dwNameSpace,query->lpNSProviderId,query->lpServiceClassId,flags,lookup);
}

static DWORD nla_text(const WCHAR *s,BOOL wide,void *out)
{
    DWORD size=0;
    if (!wide) {
        size=WideCharToMultiByte(CP_ACP,0,s,-1,NULL,0,NULL,NULL);
        if (out) WideCharToMultiByte(CP_ACP,0,s,-1,out,size,NULL,NULL);
        return size;
    }
    while (s[size]) ++size;
    size=(size+1)*sizeof(*s);
    if (out) memcpy(out,s,size);
    return size;
}

static int pack_nla(const struct adapter *network,BOOL wide,DWORD flags,DWORD *size,void *buffer)
{
    _Static_assert(sizeof(WSAQUERYSETW)==sizeof(WSAQUERYSETA),"query layout");
    const DWORD name=(flags&LUP_RETURN_NAME) ? nla_text(network->name,wide,NULL) : 0;
    const DWORD comment=(flags&LUP_RETURN_COMMENT) ? nla_text(network->description,wide,NULL) : 0;
    const DWORD blob=(flags&LUP_RETURN_BLOB) ?
        offsetof(NLA_BLOB,data.interfaceData.adapterName)+nla_text(network->name,FALSE,NULL) : 0;
    const DWORD padding=wide && (name || comment) ? blob&1 : 0;
    const DWORD needed=sizeof(WSAQUERYSETW)+name+comment+(blob ? sizeof(BLOB)+blob+padding : 0);
    if (!buffer || *size<needed) {
        *size=needed;
        return WSAEFAULT;
    }
    memset(buffer,0,needed);
    WSAQUERYSETW query={.dwSize=sizeof(query),.dwNameSpace=NS_NLA};
    BYTE *p=(BYTE *)buffer+sizeof(query);
    // Keep the BLOB and NLA_BLOB aligned even for odd byte ANSI names.
    if (blob) {
        query.lpBlob=(BLOB *)p;
        p+=sizeof(BLOB);
        query.lpBlob->cbSize=blob;
        query.lpBlob->pBlobData=p;
        NLA_BLOB *item=(NLA_BLOB *)p;
        item->header.type=NLA_INTERFACE;
        item->header.dwSize=blob;
        item->data.interfaceData.dwType=network->type;
        nla_text(network->name,FALSE,item->data.interfaceData.adapterName);
        p+=blob+padding;
    }
    if (name) {
        query.lpszServiceInstanceName=(void *)p;
        p+=nla_text(network->name,wide,p);
    }
    if (comment) {
        query.lpszComment=(void *)p;
        nla_text(network->description,wide,p);
    }
    memcpy(buffer,&query,sizeof(query));
    *size=needed;
    return 0;
}

static int next_nla(HANDLE handle,BOOL wide,DWORD flags,DWORD *size,void *buffer)
{
    if (!size) return fail(WSAEFAULT);
    EnterCriticalSection(&socket_cs);
    struct nla_lookup *entry=lookups;
    while (entry && entry!=handle) entry=entry->next;
    int error=!num_startup ? WSANOTINITIALISED : !entry ? WSA_INVALID_HANDLE : WSA_E_NO_MORE;
    if (entry && num_startup) {
        if (entry->pending && (flags&LUP_FLUSHPREVIOUS)) entry->index++;
        entry->pending=FALSE;
        while (entry->index<entry->adapters.count) {
            const struct adapter *network=entry->adapters.entries[entry->index];
            if (network->oper_status==IfOperStatusUp) {
                DWORD fields=entry->flags&LUP_RETURN_ALL;
                if (flags&LUP_RETURN_ALL) fields&=flags;
                error=pack_nla(network,wide,fields,size,buffer);
                if (error) entry->pending=TRUE;
                else entry->index++;
                break;
            }
            entry->index++;
        }
    }
    LeaveCriticalSection(&socket_cs);
    return error ? fail(error) : 0;
}

int WINAPI WSALookupServiceNextW(HANDLE handle,DWORD flags,DWORD *size,WSAQUERYSETW *results)
{
    return next_nla(handle,TRUE,flags,size,results);
}

int WINAPI WSALookupServiceNextA(HANDLE handle,DWORD flags,DWORD *size,WSAQUERYSETA *results)
{
    return next_nla(handle,FALSE,flags,size,results);
}

int WINAPI WSALookupServiceEnd(HANDLE handle)
{
    EnterCriticalSection(&socket_cs);
    struct nla_lookup **link=&lookups;
    while (*link && *link!=handle) link=&(*link)->next;
    int error=!num_startup ? WSANOTINITIALISED : !*link ? WSA_INVALID_HANDLE : 0;
    if (!error) {
        struct nla_lookup *entry=*link;
        *link=entry->next;
        free_nla(entry);
    }
    LeaveCriticalSection(&socket_cs);
    return error ? fail(error) : 0;
}
