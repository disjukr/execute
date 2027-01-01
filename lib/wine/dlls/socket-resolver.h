/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine ws2_32/protocol.c resolves the name through the guest network
 * adapter. An application may release all its storage as soon as a
 * cancellation or timeout completes, even if that adapter is still busy.
 */
#include "relative-timer-clock.h"
#include "wine-wide-resolver.inc"

static int lookup_status(int code)
{
    if (code) WSASetLastError(code);
    return code;
}

static struct addrinfo lookup_hints(int flags,int family,int type,int protocol)
{
    return (struct addrinfo){.ai_flags=flags,.ai_family=family,.ai_socktype=type,.ai_protocol=protocol};
}

int WSAAPI GetAddrInfoW(const WCHAR *node,const WCHAR *service,const ADDRINFOW *hints,ADDRINFOW **result)
{
    ADDRINFOEXW *first;
    struct addrinfo ansi;
    if (!result) return lookup_status(WSAEFAULT);
    *result=NULL;
    if (!resolver_available()) return lookup_status(WSANOTINITIALISED);
    if (hints) ansi=lookup_hints(hints->ai_flags,hints->ai_family,hints->ai_socktype,hints->ai_protocol);
    int error=getaddrinfoW(node,service,hints ? &ansi : NULL,&first);
    if (error) return lookup_status(error);
    /* As in Wine, the two structures have a common prefix through ai_addr. */
    for (ADDRINFOEXW *item=first;item;item=item->ai_next)
        ((ADDRINFOW *)item)->ai_next=(ADDRINFOW *)item->ai_next;
    *result=(ADDRINFOW *)first;
    return 0;
}

struct address_query {
    struct address_query *next;
    HANDLE token;
    OVERLAPPED *op;
    LPLOOKUPSERVICE_COMPLETION_ROUTINE callback;
    ADDRINFOEXW **result;
    PTP_TIMER timer;
    ULONGLONG deadline;
    BOOL private_event;
    struct addrinfo hints;
    const WCHAR *node,*service;
    WCHAR names[];
};
static struct address_query *address_queries;
static ULONG_PTR next_query;

/* Final WSACleanup holds socket_cs. Suppress user notifications, but
 * unblock a synchronous caller waiting on the resolver's own event. */
static void abandon_address_queries(void)
{
    while (address_queries) {
        struct address_query *query=address_queries;
        address_queries=query->next;
        if (query->timer) CloseThreadpoolTimer(query->timer);
        __atomic_store_n(&query->op->Internal,WSA_OPERATION_ABORTED,__ATOMIC_RELEASE);
        if (query->private_event) SetEvent(query->op->hEvent);
        query->op=NULL;
    }
}

/* The worker owns the allocation. Exactly one of the resolver, timer, or
 * caller can detach a live query. Copy what we need while holding the lock,
 * then complete without the lock so the application can submit another. */
static BOOL complete_address_query(HANDLE token,int status,ADDRINFOEXW *addresses)
{
    struct address_query **link,*query;
    EnterCriticalSection(&socket_cs);
    for (link=&address_queries;*link;link=&(*link)->next)
        if ((*link)->token==token) break;
    if (!(query=*link)) {
        LeaveCriticalSection(&socket_cs);
        FreeAddrInfoExW(addresses);
        return FALSE;
    }
    *link=query->next;
    OVERLAPPED *op=query->op;
    query->op=NULL;
    HANDLE event=op->hEvent;
    PTP_TIMER timer=query->timer;
    LPLOOKUPSERVICE_COMPLETION_ROUTINE callback=query->callback;
    *query->result=addresses;
    op->Pointer=query->result;
    __atomic_store_n(&op->Internal,status,__ATOMIC_RELEASE);
    LeaveCriticalSection(&socket_cs);
    if (timer) CloseThreadpoolTimer(timer);
    if (callback) callback(status,0,(WSAOVERLAPPED *)op);
    else SetEvent(event);
    return TRUE;
}

static void CALLBACK resolve_address(PTP_CALLBACK_INSTANCE instance,void *context)
{
    struct address_query *query=context;
    ADDRINFOEXW *addresses=NULL;
    EnterCriticalSection(&socket_cs);
    BOOL active=!!query->op;
    BOOL timed=active && query->timer;
    LeaveCriticalSection(&socket_cs);
    if (active) {
        int error=getaddrinfoW(query->node,query->service,&query->hints,&addresses);
        /* The timer worker may still be starting when a late reply
         * arrives. Enforce the same deadline on the resolver path.
         * Cancellation and notification still go through the token. */
        if (timed && relative_timer_clock()>=query->deadline) {
            FreeAddrInfoExW(addresses);
            addresses=NULL;
            error=WSAETIMEDOUT;
        }
        complete_address_query(query->token,error,addresses);
    }
    free(query);
}

static void CALLBACK expire_address(PTP_CALLBACK_INSTANCE instance,void *token,PTP_TIMER timer)
{
    complete_address_query(token,WSAETIMEDOUT,NULL);
}

static int submit_address_query(const WCHAR *node,const WCHAR *service,struct addrinfo hints,
                                ADDRINFOEXW **result,const struct timeval *timeout,OVERLAPPED *op,
                                LPLOOKUPSERVICE_COMPLETION_ROUTINE callback,HANDLE *handle,BOOL private_event)
{
    SIZE_T nl=node ? (SIZE_T)lstrlenW(node)+1 : 0;
    SIZE_T sl=service ? (SIZE_T)lstrlenW(service)+1 : 0;
    struct address_query *query=malloc(sizeof(*query)+(nl+sl)*sizeof(WCHAR));
    if (!query) return WSA_NOT_ENOUGH_MEMORY;
    query->op=op;
    query->callback=callback;
    query->private_event=private_event;
    query->result=result;
    query->hints=hints;
    query->node=node ? memcpy(query->names,node,nl*sizeof(WCHAR)) : NULL;
    query->service=service ? memcpy(query->names+nl,service,sl*sizeof(WCHAR)) : NULL;

    EnterCriticalSection(&socket_cs);
    if (!num_startup) {
        LeaveCriticalSection(&socket_cs);
        free(query);
        return WSANOTINITIALISED;
    }
    query->token=(HANDLE)++next_query;
    query->timer=timeout ? CreateThreadpoolTimer(expire_address,query->token,NULL) : NULL;
    if (timeout && !query->timer) goto failed;
    if (op->hEvent && !ResetEvent(op->hEvent)) goto failed;
    op->Internal=WSAEINPROGRESS;
    op->Pointer=result;
    if (!TrySubmitThreadpoolCallback(resolve_address,query,NULL)) goto failed;
    query->next=address_queries;
    address_queries=query;
    if (handle) *handle=query->token;
    if (timeout) {
        LARGE_INTEGER due;
        LONGLONG ticks=(LONGLONG)timeout->tv_sec*10000000+(LONGLONG)timeout->tv_usec*10;
        query->deadline=relative_timer_clock()+ticks;
        due.QuadPart=-ticks;
        SetThreadpoolTimer(query->timer,(FILETIME *)&due,0,0);
    }
    LeaveCriticalSection(&socket_cs);
    return WSA_IO_PENDING;
failed:
    op->Internal=GetLastError();
    if (query->timer) CloseThreadpoolTimer(query->timer);
    LeaveCriticalSection(&socket_cs);
    free(query);
    return op->Internal;
}

int WSAAPI GetAddrInfoExCancel(HANDLE *handle)
{
    if (!handle || !*handle || !complete_address_query(*handle,WSA_E_CANCELLED,NULL))
        return lookup_status(WSA_INVALID_HANDLE);
    return 0;
}

int WSAAPI GetAddrInfoExOverlappedResult(OVERLAPPED *op)
{
    return op ? __atomic_load_n(&op->Internal,__ATOMIC_ACQUIRE) : WSAEINVAL;
}

int WSAAPI GetAddrInfoExW(const WCHAR *node,const WCHAR *service,DWORD space,GUID *provider,
                          const ADDRINFOEXW *hints,ADDRINFOEXW **result,struct timeval *timeout,
                          OVERLAPPED *op,LPLOOKUPSERVICE_COMPLETION_ROUTINE callback,HANDLE *handle)
{
    struct addrinfo ansi={0};
    if (!result) return lookup_status(WSAEFAULT);
    *result=NULL;
    if (handle) *handle=NULL;
    if (!resolver_available()) return lookup_status(WSANOTINITIALISED);
    if ((space!=NS_DNS && space!=NS_ALL) || (provider && !same_provider(provider,&dns_provider)) ||
        (timeout && (timeout->tv_sec<0 || timeout->tv_usec<0 || timeout->tv_usec>=1000000)) ||
        (callback && (!op || op->hEvent)) || (op && !callback && !op->hEvent))
        return lookup_status(WSAEINVAL);
    if (hints) ansi=lookup_hints(hints->ai_flags,hints->ai_family,hints->ai_socktype,hints->ai_protocol);
    if (!op && !timeout)
        return lookup_status(getaddrinfoW(node,service,hints ? &ansi : NULL,result));
    if (op)
        return lookup_status(submit_address_query(node,service,ansi,result,timeout,op,callback,handle,FALSE));

    OVERLAPPED sync={.hEvent=CreateEventW(NULL,TRUE,FALSE,NULL)};
    if (!sync.hEvent) return lookup_status(WSA_NOT_ENOUGH_MEMORY);
    int error=submit_address_query(node,service,ansi,result,timeout,&sync,NULL,NULL,TRUE);
    if (error==WSA_IO_PENDING) {
        WaitForSingleObject(sync.hEvent,INFINITE);
        error=GetAddrInfoExOverlappedResult(&sync);
    }
    CloseHandle(sync.hEvent);
    return lookup_status(error);
}
