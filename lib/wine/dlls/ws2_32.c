/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Local endpoints and optional outbound Winsock transport. Port ownership
 * and local listeners stay in the guest process. */
#define WINSOCK_API_LINKAGE
#define FD_SETSIZE 256
#ifdef _WIN64
#define WIN32_NO_STATUS
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#ifdef _WIN64
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <mstcpip.h>
#endif
#include <windows.h>
#include <limits.h>
#include <ctype.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>
#include "../../process/process-services.h"

#ifndef SO_RANDOMIZE_PORT
#define SO_RANDOMIZE_PORT 0x3005
#endif

unsigned GuiRequest(HWND,unsigned,unsigned,void *);
static BOOL network_enabled;

struct network_request {
    DWORD serial,slot,flags,length,error,family;
    UINT64 data;
    struct sockaddr_in6 address;
};
_Static_assert(offsetof(struct network_request,address)==32 && sizeof(struct sockaddr_in6)==28,
               "Winsock transport");
enum { CONNECTING=1, WRITABLE=2, READABLE=4, PEER_EOF=8 };

static DWORD network_call(unsigned op,void *request)
{
    return GuiRequest(NULL,GUI_GUEST_NETWORK,op,request);
}

#define TRACE(...) ((void)0)
#define TRACE_ON(...) 0
#define ERR_(channel) TRACE
#ifndef AI_DNS_ONLY
#define AI_DNS_ONLY 0x10
#endif
#ifdef _WIN64
#define NT_SUCCESS(status) ((LONG)(status)>=0)
#define ERR(...) ((void)0)
static HANDLE overlapped_event(SOCKET socket,const OVERLAPPED *op)
{
    return op->hEvent ? (HANDLE)((UINT_PTR)op->hEvent&~(UINT_PTR)1) : (HANDLE)socket;
}
__declspec(dllimport) LONG WINAPI RtlIpv6StringToAddressA(const char *,const char **,IN6_ADDR *);
#endif
static char *get_fqdn(void);
static int do_getaddrinfo(const char *,const char *,const struct addrinfo *,struct addrinfo **);
static int dns_only_query(const char *node,const struct addrinfo *hints,struct addrinfo **info)
{
    return do_getaddrinfo(node,NULL,hints,info);
}
#define RtlUlongByteSwap __builtin_bswap32
#define RtlUshortByteSwap __builtin_bswap16
static unsigned num_startup;
struct nla_lookup {
    struct nla_lookup *next;
};
static struct nla_lookup *lookups;
static struct retry { DWORD tid, ip, port, tick, debt; } retries[16];
static SOCKET socket_list[256];
static const unsigned socket_list_size=ARRAYSIZE(socket_list);
static CRITICAL_SECTION socket_cs={.LockCount=-1};
static void close_endpoint(unsigned slot);
static void free_host_entries(void);

static char *copy_description(char *dst,const char *src)
{
    char *p=dst;
    while ((*p++=*src++)) {}
    return dst;
}
#define strcpy copy_description
#define WSAStartup wine_WSAStartup
#define WSACleanup wine_WSACleanup
static int WS2_recv_base(SOCKET,WSABUF *,DWORD,DWORD *,DWORD *,struct sockaddr *,int *,
                         OVERLAPPED *,LPWSAOVERLAPPED_COMPLETION_ROUTINE,WSABUF *);
static int WS2_sendto(SOCKET,WSABUF *,DWORD,DWORD *,DWORD,const struct sockaddr *,int,
                      OVERLAPPED *,LPWSAOVERLAPPED_COMPLETION_ROUTINE);
#include "wine-winsock.inc"
#undef WSACleanup
#undef WSAStartup
#undef strcpy

static int fail(int error)
{
    WSASetLastError(error);
    return SOCKET_ERROR;
}

static BOOL same_provider(const GUID *a,const GUID *b)
{
    return !__builtin_memcmp(a,b,sizeof(*a));
}

static BOOL resolver_available(void)
{
    EnterCriticalSection(&socket_cs);
    BOOL started=!!num_startup;
    LeaveCriticalSection(&socket_cs);
    return started;
}

#include "socket-namespaces.h"
#ifdef _WIN64
#include "socket-resolver.h"
#endif

int WINAPI WSAStartup(WORD version,WSADATA *data)
{
    EnterCriticalSection(&socket_cs);
    int status=wine_WSAStartup(version,data);
    if (!status && num_startup==1) network_enabled=!!network_call(NET_AVAILABLE,NULL);
    LeaveCriticalSection(&socket_cs);
    return status;
}

int WINAPI WSACleanup(void)
{
    EnterCriticalSection(&socket_cs);
    int status=wine_WSACleanup();
    if (!num_startup) {
#ifdef _WIN64
        abandon_address_queries();
#endif
        while (lookups) {
            struct nla_lookup *old=lookups;
            lookups=old->next;
            HeapFree(GetProcessHeap(),0,old);
        }
        for (unsigned i=0;i<ARRAYSIZE(retries);i++) retries[i].tid=0;
        free_host_entries();
    }
    LeaveCriticalSection(&socket_cs);
    return status;
}

/* The guest has no host network adapters. A Network Location Awareness
 * query is a valid enumeration over an empty snapshot, even when a custom
 * transport supplies outbound sockets. Never expose host network names. */
static int begin_nla(DWORD space,const GUID *provider,HANDLE *lookup)
{
    EnterCriticalSection(&socket_cs);
    int error=0;
    if (!num_startup) error=WSANOTINITIALISED;
    else if ((space!=NS_NLA && !(space==NS_ALL && provider)) ||
             (provider && !same_provider(provider,&nla_provider))) error=WSASERVICE_NOT_FOUND;
    else {
        struct nla_lookup *entry=HeapAlloc(GetProcessHeap(),0,sizeof(*entry));
        if (!entry) error=WSA_NOT_ENOUGH_MEMORY;
        else {
            entry->next=lookups;
            *lookup=lookups=entry;
        }
    }
    LeaveCriticalSection(&socket_cs);
    return error ? fail(error) : 0;
}

int WINAPI WSALookupServiceBeginW(WSAQUERYSETW *query,DWORD flags,HANDLE *lookup)
{
    if (!query || !lookup || query->dwSize<sizeof(*query)) return fail(WSAEFAULT);
    return begin_nla(query->dwNameSpace,query->lpNSProviderId,lookup);
}

int WINAPI WSALookupServiceBeginA(WSAQUERYSETA *query,DWORD flags,HANDLE *lookup)
{
    if (!query || !lookup || query->dwSize<sizeof(*query)) return fail(WSAEFAULT);
    return begin_nla(query->dwNameSpace,query->lpNSProviderId,lookup);
}

static int query_nla(HANDLE handle,BOOL close)
{
    EnterCriticalSection(&socket_cs);
    struct nla_lookup **link=&lookups;
    while (*link && *link!=handle) link=&(*link)->next;
    int error=!num_startup ? WSANOTINITIALISED : !*link ? WSA_INVALID_HANDLE : 0;
    if (!error && close) {
        struct nla_lookup *entry=*link;
        *link=entry->next;
        HeapFree(GetProcessHeap(),0,entry);
    }
    LeaveCriticalSection(&socket_cs);
    return error ? fail(error) : close ? 0 : fail(WSA_E_NO_MORE);
}

int WINAPI WSALookupServiceNextW(HANDLE handle,DWORD flags,DWORD *size,WSAQUERYSETW *results)
{
    if (!size) return fail(WSAEFAULT);
    return query_nla(handle,FALSE);
}
int WINAPI WSALookupServiceNextA(HANDLE handle,DWORD flags,DWORD *size,WSAQUERYSETA *results)
{
    if (!size) return fail(WSAEFAULT);
    return query_nla(handle,FALSE);
}
int WINAPI WSALookupServiceEnd(HANDLE handle)
{
    return query_nla(handle,TRUE);
}

static int finish(int error)
{
    LeaveCriticalSection(&socket_cs);
    return error ? fail(error) : 0;
}

struct message {
    struct message *next;
    struct sockaddr_in source;
    unsigned offset, size;
    char bytes[];
};

struct endpoint {
    SOCKET socket;
    unsigned serial;
    int type, error;
    union { struct sockaddr_in local; struct sockaddr_in6 local6; };
    union { struct sockaddr_in remote; struct sockaddr_in6 remote6; };
    BOOL host, error_read;
    int receive_timeout, send_timeout, receive_buffer, send_buffer;
    BOOL nonblocking, listening, shutdown_read, shutdown_write, reset;
    BOOL reuse, exclusive, broadcast, nodelay, keepalive, dont_route, inline_data, randomize_port;
#ifdef _WIN64
    ULONG keepalive_ms, interval_ms;
    BOOL ipv6_only, overlapped;
    HANDLE event;
    LONG mask, armed;
    WSANETWORKEVENTS events;
    BOOL connect_pending;
    struct socket_request *io[2];
    unsigned pending_count;
#endif
    struct linger linger;
    struct endpoint *peer, *listener, *pending, *next;
    unsigned backlog;
    struct message *head, *tail;
    unsigned queued, packets;
};

static struct endpoint sockets[ARRAYSIZE(socket_list)];
static unsigned next_port=49152, next_serial;
#ifdef _WIN64
static void cancel_socket_io(struct endpoint *);
static void service_socket_io(struct endpoint *);
static int submit_socket_io(struct endpoint *,BOOL,WSABUF *,DWORD,DWORD *,DWORD *,OVERLAPPED *);
#endif

static int host_request(struct endpoint *s,unsigned op,struct network_request *request)
{
    request->slot=s-sockets;
    request->serial=s->serial;
    request->family=s->local.sin_family;
    return network_call(op,request);
}

static struct network_request host_status(struct endpoint *s)
{
    struct network_request status={0};
    int error=host_request(s,NET_STATUS,&status);
    if (error) status.error=error;
    return status;
}

/* A stack waiter is linked and checked under the socket lock, including
 * the transition into the wait. Each blocking call gets its own event, so
 * one receiver cannot consume the wakeup for a concurrent select. */
struct waiter { HANDLE event; struct waiter *next; };
static struct waiter *waiters;

static void wake_waiters(void)
{
    if (network_enabled) network_call(NET_WAKE,NULL);
    for (struct waiter *w=waiters;w;w=w->next) SetEvent(w->event);
}

static void rearm(struct endpoint *s,LONG events)
{
#ifdef _WIN64
    if (s->mask&events) {
        s->armed|=s->mask&events;
        wake_waiters();
    }
#endif
}

/* Take the epoch before inspecting readiness. A packet arriving between
 * the check and the wait invalidates the epoch and skips the sleep. */
struct timeout { DWORD start, duration, epoch; };

static struct timeout deadline(DWORD duration)
{
    return (struct timeout){duration ? GetTickCount() : 0,duration ? duration : INFINITE,
                            network_enabled ? network_call(NET_EPOCH,NULL) : 0};
}

static int wait_for_change(struct timeout *timeout)
{
    DWORD remaining=timeout->duration;
    if (remaining!=INFINITE) {
        DWORD elapsed=GetTickCount()-timeout->start;
        if (elapsed>=remaining) return WSAETIMEDOUT;
        remaining-=elapsed;
    }
    if (network_enabled) {
        DWORD wait[]={timeout->epoch,remaining};
        LeaveCriticalSection(&socket_cs);
        int error=network_call(NET_WAIT,wait);
        EnterCriticalSection(&socket_cs);
        timeout->epoch=network_call(NET_EPOCH,NULL);
        return error;
    }
    struct waiter waiter={CreateEventW(NULL,FALSE,FALSE,NULL),waiters};
    if (!waiter.event) return WSAENOBUFS;
    waiters=&waiter;
    LeaveCriticalSection(&socket_cs);
    DWORD status=WaitForSingleObject(waiter.event,remaining);
    EnterCriticalSection(&socket_cs);
    struct waiter **p=&waiters;
    while (*p!=&waiter) p=&(*p)->next;
    *p=waiter.next;
    CloseHandle(waiter.event);
    if (status==WAIT_TIMEOUT) return WSAETIMEDOUT;
    return status==WAIT_OBJECT_0 ? 0 : WSAEINTR;
}

static int wait_endpoint(struct endpoint *s,struct timeout *timeout)
{
    if (s->nonblocking) return WSAEWOULDBLOCK;
    unsigned serial=s->serial;
    int error=wait_for_change(timeout);
    return serial==s->serial ? error : WSAENOTSOCK;
}

static void pop_message(struct endpoint *s)
{
    struct message *msg=s->head;
    if (!(s->head=msg->next)) s->tail=NULL;
    s->queued-=msg->size-msg->offset;
    s->packets--;
    HeapFree(GetProcessHeap(),0,msg);
}

static struct endpoint *lookup(SOCKET socket)
{
    if (socket)
        for (unsigned i=0;i<socket_list_size;i++)
            if (socket_list[i]==socket && !sockets[i].listener) return sockets+i;
    return NULL;
}

static struct endpoint *acquire(SOCKET socket)
{
    EnterCriticalSection(&socket_cs);
    struct endpoint *s=lookup(socket);
    if (!s) finish(num_startup ? WSAENOTSOCK : WSANOTINITIALISED);
    return s;
}

static struct endpoint *create_endpoint(int type)
{
    for (unsigned i=0;i<socket_list_size;i++) if (!socket_list[i]) {
        HANDLE event=CreateEventW(NULL,TRUE,FALSE,NULL);
        if (!event) return NULL;
        socket_list[i]=(SOCKET)event;
        struct endpoint *s=sockets+i;
        if (!++next_serial) ++next_serial;
        *s=(struct endpoint){.socket=socket_list[i],.serial=next_serial,.type=type,
            .receive_buffer=65536,.send_buffer=65536,.local.sin_family=AF_INET};
        return s;
    }
    return NULL;
}

static void close_endpoint(unsigned slot)
{
    struct endpoint *s=sockets+slot;
#ifdef _WIN64
    cancel_socket_io(s);
#endif
    if (s->host) host_request(s,NET_CLOSE,&(struct network_request){.flags=s->linger.l_onoff && !s->linger.l_linger});
    while (s->pending) close_endpoint(s->pending-sockets);
    if (s->listener) {
        struct endpoint **p=&s->listener->pending;
        while (*p!=s) p=&(*p)->next;
        *p=s->next;
    }
    if (s->peer) {
        if (s->listener || (s->linger.l_onoff && !s->linger.l_linger)) {
            s->peer->reset=TRUE;
            while (s->peer->head) pop_message(s->peer);
        }
        s->peer->peer=NULL;
    }
    while (s->head) pop_message(s);
    CloseHandle((HANDLE)socket_list[slot]);
    socket_list[slot]=0;
    s->serial=0;
    wake_waiters();
}

#include "socket-protocols.h"

static SOCKET open_endpoint(int af,int type,int protocol,GROUP group,DWORD flags,
                            const GUID *provider,DWORD catalog_id)
{
    EnterCriticalSection(&socket_cs);
    if (!num_startup) return finish(WSANOTINITIALISED);
    if (provider) {
        const WSAPROTOCOL_INFOW *entry=NULL;
        for (unsigned i=0;i<ARRAYSIZE(supported_protocols);i++)
            if (supported_protocols[i].dwCatalogEntryId==catalog_id &&
                same_provider(provider,&supported_protocols[i].ProviderId)) entry=&supported_protocols[i];
        if (!entry) return finish(WSAEINVAL);
        if (!af || af==FROM_PROTOCOL_INFO) af=entry->iAddressFamily;
        if (!type || type==FROM_PROTOCOL_INFO) type=entry->iSocketType;
        if (!protocol || protocol==FROM_PROTOCOL_INFO) protocol=entry->iProtocol;
        if (af!=entry->iAddressFamily || type!=entry->iSocketType || protocol!=entry->iProtocol)
            return finish(WSAEINVAL);
    }
    if (af!=AF_INET && !(network_enabled && af==AF_INET6)) return finish(WSAEAFNOSUPPORT);
    if (type!=SOCK_STREAM && type!=SOCK_DGRAM) return finish(WSAESOCKTNOSUPPORT);
    if (protocol && protocol!=(type==SOCK_STREAM ? IPPROTO_TCP : IPPROTO_UDP))
        return finish(WSAEPROTONOSUPPORT);
    if (group || (flags&~(WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT))) return finish(WSAEINVAL);
    struct endpoint *s=create_endpoint(type);
    if (!s) return finish(WSAEMFILE);
    s->local.sin_family=af;
#ifdef _WIN64
    s->ipv6_only=af==AF_INET6;
    s->overlapped=!!(flags&WSA_FLAG_OVERLAPPED);
#endif
    SOCKET socket=s->socket;
    LeaveCriticalSection(&socket_cs);
    return socket;
}

SOCKET WINAPI WSASocketW(int af,int type,int protocol,WSAPROTOCOL_INFOW *info,GROUP group,DWORD flags)
{
    return open_endpoint(af,type,protocol,group,flags,info ? &info->ProviderId : NULL,
                         info ? info->dwCatalogEntryId : 0);
}

SOCKET WINAPI WSASocketA(int af,int type,int protocol,WSAPROTOCOL_INFOA *info,GROUP group,DWORD flags)
{
    return open_endpoint(af,type,protocol,group,flags,info ? &info->ProviderId : NULL,
                         info ? info->dwCatalogEntryId : 0);
}

int WINAPI closesocket(SOCKET socket)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    close_endpoint(s-sockets);
    return finish(0);
}

static BOOL loopback(ULONG address)
{
    return (ntohl(address)>>24)==127;
}

static int address_size(const struct sockaddr_in *address)
{
    return address->sin_family==AF_INET6 ? sizeof(struct sockaddr_in6) : sizeof(*address);
}

static int check_address(const struct endpoint *s,const struct sockaddr *address,int length)
{
    if (!address || length<(int)sizeof(struct sockaddr_in)) return WSAEFAULT;
    if (address->sa_family!=s->local.sin_family) return WSAEAFNOSUPPORT;
    return length<address_size(&s->local) ? WSAEFAULT : 0;
}

static int write_address(struct sockaddr *out,int *len,const struct sockaddr_in *address)
{
    int size=address_size(address);
    if (!out || !len || *len<size) return WSAEFAULT;
    __builtin_memcpy(out,address,size);
    *len=size;
    return 0;
}

static int bind_address(struct endpoint *s,const struct sockaddr_in *address)
{
    if (s->local.sin_port) return WSAEINVAL;
    BOOL ipv6=s->local.sin_family==AF_INET6;
    ULONG ip=address->sin_addr.s_addr;
    if (ipv6) {
        const struct in6_addr *a=&((const struct sockaddr_in6 *)address)->sin6_addr;
        if (!IN6_IS_ADDR_UNSPECIFIED(a)) return WSAEADDRNOTAVAIL;
    } else if (ip!=INADDR_ANY && !loopback(ip)) return WSAEADDRNOTAVAIL;
    /* Only choose a guest port. The transport owns its host-side socket.
     * An odd stride visits each of the 2^14 candidates once on collision. */
    unsigned random=0;
    if (!address->sin_port && s->randomize_port &&
        !GuiRequest(NULL,GUI_GUEST_RANDOM,sizeof(random),&random)) return WSAENOBUFS;
    for (unsigned round=0;round<16384;round++) {
        USHORT port=address->sin_port;
        if (!port && s->randomize_port)
            port=htons(49152+((random+round*((random>>16)|1))&16383));
        else if (!port) {
            port=htons(next_port++);
            if (next_port>65535) next_port=49152;
        }
        unsigned i;
        for (i=0;i<socket_list_size;i++) {
            struct endpoint *other=sockets+i;
            if (!socket_list[i] || other->type!=s->type || other->local.sin_port!=port ||
                other->local.sin_family!=s->local.sin_family) continue;
            ULONG bound=other->local.sin_addr.s_addr;
            if (ip && bound && ip!=bound) continue;
            if (address->sin_port && s->reuse && !other->exclusive) continue;
            break;
        }
        if (i==socket_list_size) {
            s->local.sin_addr=address->sin_addr;
            s->local.sin_port=port;
            return 0;
        }
        if (address->sin_port) return WSAEADDRINUSE;
    }
    return WSAENOBUFS;
}

int WINAPI bind(SOCKET socket,const struct sockaddr *address,int length)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    int error=check_address(s,address,length);
    return finish(error ? error : bind_address(s,(const struct sockaddr_in *)address));
}

int WINAPI getsockname(SOCKET socket,struct sockaddr *address,int *length)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    return finish(s->local.sin_port ? write_address(address,length,&s->local) : WSAEINVAL);
}

int WINAPI getpeername(SOCKET socket,struct sockaddr *address,int *length)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if (s->host && s->type==SOCK_STREAM) {
        struct network_request status=host_status(s);
        if (status.error || (status.flags&CONNECTING)) return finish(WSAENOTCONN);
    }
    return finish(s->remote.sin_port ? write_address(address,length,&s->remote) : WSAENOTCONN);
}

int WINAPI listen(SOCKET socket,int backlog)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if (s->type!=SOCK_STREAM || s->local.sin_family!=AF_INET) return finish(WSAEOPNOTSUPP);
    if (!s->local.sin_port) return finish(WSAEINVAL);
    if (s->remote.sin_port) return finish(WSAEISCONN);
    s->listening=TRUE;
    s->backlog=backlog<0 || (unsigned)backlog>socket_list_size ? socket_list_size : backlog ? backlog : 1;
    return finish(0);
}

static int bind_implicit(struct endpoint *s,BOOL local)
{
    if (s->local.sin_port) return 0;
    if (s->local.sin_family==AF_INET6) return bind_address(s,&s->local);
    struct sockaddr_in address={.sin_family=AF_INET};
    if (local) address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    return bind_address(s,&address);
}

static struct sockaddr_in local_address(const struct endpoint *s)
{
    struct sockaddr_in addr=s->local;
    if (!addr.sin_addr.s_addr) addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    return addr;
}

static struct endpoint *destination(int type,const struct sockaddr_in *dest,const struct sockaddr_in *source)
{
    for (unsigned i=0;i<socket_list_size;i++) {
        struct endpoint *s=sockets+i;
        if (!socket_list[i] || s->local.sin_family!=AF_INET || s->type!=type ||
            s->local.sin_port!=dest->sin_port ||
            (s->local.sin_addr.s_addr && s->local.sin_addr.s_addr!=dest->sin_addr.s_addr)) continue;
        if (type==SOCK_STREAM && !s->listening) continue;
        if (s->remote.sin_port && (s->remote.sin_port!=source->sin_port ||
                s->remote.sin_addr.s_addr!=source->sin_addr.s_addr)) continue;
        return s;
    }
    return NULL;
}

static int queue_connection(struct endpoint *client,const struct sockaddr_in *dest)
{
    struct sockaddr_in source=local_address(client);
    struct endpoint *listener=destination(SOCK_STREAM,dest,&source);
    if (!listener) return WSAECONNREFUSED;
    unsigned remaining=listener->backlog;
    struct endpoint **tail=&listener->pending;
    while (*tail && remaining) {
        tail=&(*tail)->next;
        --remaining;
    }
    if (!remaining) return WSAECONNREFUSED;
    struct endpoint *child=create_endpoint(SOCK_STREAM);
    if (!child) return WSAENOBUFS;
    child->peer=client;
    child->listener=listener;
    child->local=*dest;
    child->remote=source;
    child->nonblocking=listener->nonblocking;
    child->receive_timeout=listener->receive_timeout;
    child->send_timeout=listener->send_timeout;
    child->receive_buffer=listener->receive_buffer;
    child->send_buffer=listener->send_buffer;
    child->keepalive=listener->keepalive;
#ifdef _WIN64
    child->keepalive_ms=listener->keepalive_ms;
    child->interval_ms=listener->interval_ms;
    child->overlapped=listener->overlapped;
#endif
    child->nodelay=listener->nodelay;
    child->linger=listener->linger;
    *tail=child;
    client->peer=child;
    client->local=source;
    client->remote=*dest;
    return 0;
}

SOCKET WINAPI accept(SOCKET socket,struct sockaddr *address,int *length)
{
    struct endpoint *s=acquire(socket);
    if (!s) return INVALID_SOCKET;
    if (!s->listening) return finish(WSAEINVAL);
    rearm(s,FD_ACCEPT);
    struct timeout timeout=deadline(s->receive_timeout);
    while (!s->pending) {
        int error=wait_endpoint(s,&timeout);
        if (error) return finish(error);
    }
    struct endpoint *child=s->pending;
    if (address && write_address(address,length,&child->remote)) return finish(WSAEFAULT);
    s->pending=child->next;
    child->listener=child->next=NULL;
#ifdef _WIN64
    child->event=s->event;
    child->mask=child->armed=s->mask;
#endif
    SOCKET result=child->socket;
    LeaveCriticalSection(&socket_cs);
    return result;
}

/* A blocking TCP connect to an unreachable network has no host I/O in
 * this backend. Reopening a socket in a tight retry loop can otherwise
 * spend a core creating and closing handles. Track a short burst per
 * thread and destination. Collisions just forget the previous burst.
 * Allow eight immediate attempts, then at most one timer tick of
 * backoff per call. Release the lock before waiting. */
static int unreachable(struct endpoint *s,const struct sockaddr_in *dest)
{
    if (s->type!=SOCK_STREAM || s->nonblocking) return finish(WSAENETUNREACH);
    const DWORD quantum=USER_TIMER_MINIMUM, burst=8*quantum;
    DWORD now=GetTickCount(),tid=GetCurrentThreadId(),ip=dest->sin_addr.s_addr,port=dest->sin_port;
    struct retry *r=&retries[((tid>>2)^ntohl(ip)^ntohs(port))%ARRAYSIZE(retries)];
    DWORD elapsed=now-r->tick,delay=0;
    DWORD debt=r->tid==tid && r->ip==ip && r->port==port && elapsed<r->debt ? r->debt-elapsed : 0;
    if (debt>burst) debt=burst;
    debt+=quantum;
    *r=(struct retry){tid,ip,port,now,debt};
    if (debt>burst) delay=debt-burst;
    if (s->send_timeout>0 && delay>(DWORD)s->send_timeout) delay=s->send_timeout;
    LeaveCriticalSection(&socket_cs);
    if (delay) Sleep(delay);
    return fail(WSAENETUNREACH);
}

static int open_host(struct endpoint *s,const struct sockaddr_in *dest)
{
    struct network_request request={0};
    if (s->host) return 0;
    if (dest) __builtin_memcpy(&request.address,dest,address_size(dest));
    int error=host_request(s,s->type==SOCK_DGRAM ? NET_OPEN_UDP : NET_CONNECT,&request);
    if (!error) s->host=TRUE;
    return error;
}

int WINAPI connect(SOCKET socket,const struct sockaddr *address,int length)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    int error=check_address(s,address,length);
    if (error) return finish(error);
    const struct sockaddr_in *dest=(const struct sockaddr_in *)address;
    if (s->listening || !dest->sin_port) return finish(WSAEINVAL);
    if (s->type==SOCK_STREAM && s->remote.sin_port) {
        if (s->host && (host_status(s).flags&CONNECTING)) return finish(WSAEALREADY);
        return finish(WSAEISCONN);
    }
    BOOL local=dest->sin_family==AF_INET && loopback(dest->sin_addr.s_addr);
    if (!local && !network_enabled) return unreachable(s,dest);
    if ((error=bind_implicit(s,local))) return finish(error);
    if (s->type==SOCK_DGRAM) {
        __builtin_memcpy(&s->remote6,dest,address_size(dest));
        if (s->host) return finish(host_request(s,NET_SET_PEER,&(struct network_request){.address=s->remote6}));
        return finish(0);
    }
    struct sockaddr_in source=local_address(s);
    if (!network_enabled || (local && destination(SOCK_STREAM,dest,&source))) {
        error=queue_connection(s,dest);
        s->error=s->nonblocking ? error : 0;
#ifdef _WIN64
        s->connect_pending=!!(s->mask&FD_CONNECT);
#endif
        wake_waiters();
        return finish(s->nonblocking ? WSAEWOULDBLOCK : error);
    }
    if ((error=open_host(s,dest))) return finish(error);
    __builtin_memcpy(&s->remote6,dest,address_size(dest));
#ifdef _WIN64
    s->connect_pending=!!(s->mask&FD_CONNECT);
#endif
    if (s->nonblocking) return finish(WSAEWOULDBLOCK);
    struct timeout timeout=deadline(s->send_timeout);
    for (;;) {
        struct network_request status=host_status(s);
        if (!(status.flags&CONNECTING)) return finish(status.error);
        if ((error=wait_endpoint(s,&timeout))) {
            if (error==WSAETIMEDOUT) {
                host_request(s,NET_CLOSE,&(struct network_request){0});
                s->host=FALSE;
                s->remote.sin_port=0;
            }
            return finish(error);
        }
    }
}

int WINAPI shutdown(SOCKET socket,int how)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if ((unsigned)how>SD_BOTH) return finish(WSAEINVAL);
    if (!s->remote.sin_port) return finish(WSAENOTCONN);
    if (s->host && how!=SD_RECEIVE && !s->shutdown_write) {
        int error=host_request(s,NET_SHUTDOWN,&(struct network_request){0});
        if (error) return finish(error);
    }
    if (how!=SD_SEND) s->shutdown_read=TRUE;
    if (how!=SD_RECEIVE) s->shutdown_write=TRUE;
    wake_waiters();
    return finish(0);
}

int WINAPI ioctlsocket(SOCKET socket,LONG cmd,ULONG *value)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if (!value) return finish(WSAEFAULT);
    switch ((ULONG)cmd) {
    case FIONBIO:
#ifdef _WIN64
        if (!*value && s->mask) return finish(WSAEINVAL);
#endif
        s->nonblocking=!!*value;
        break;
    case FIONREAD: *value=s->queued+(s->host ? host_status(s).length : 0); break;
    default: return finish(WSAEINVAL);
    }
    return finish(0);
}

#ifdef _WIN64
int WINAPI WSAIoctl(SOCKET socket,DWORD code,void *in,DWORD in_size,void *out,DWORD out_size,
                    DWORD *returned,WSAOVERLAPPED *overlapped,LPWSAOVERLAPPED_COMPLETION_ROUTINE routine)
{
    if (overlapped || routine) return fail(WSAEOPNOTSUPP);
    if (!returned) return fail(WSAEFAULT);
    *returned=0;
    if (code==FIONBIO || code==FIONREAD) {
        BOOL read=code==FIONREAD;
        if ((read ? out_size : in_size)<sizeof(ULONG)) return fail(WSAEFAULT);
        int result=ioctlsocket(socket,code,read ? out : in);
        if (read && !result) *returned=sizeof(ULONG);
        return result;
    }
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if (code==SIO_KEEPALIVE_VALS && s->type==SOCK_STREAM) {
        struct tcp_keepalive keep;
        if (!in || in_size<sizeof(keep)) return finish(WSAEFAULT);
        __builtin_memcpy(&keep,in,sizeof(keep));
        /* Like TCP_NODELAY, this is a guest socket setting. The stream
         * provider owns the underlying transport and its timing policy. */
        s->keepalive=!!keep.onoff;
        s->keepalive_ms=keep.keepalivetime;
        s->interval_ms=keep.keepaliveinterval;
        return finish(0);
    }
    return finish(WSAEOPNOTSUPP);
}
#endif

static int *integer_option(struct endpoint *s,int level,int option)
{
#ifdef _WIN64
    if (level==IPPROTO_IPV6 && s->local.sin_family==AF_INET6 && option==IPV6_V6ONLY)
        return &s->ipv6_only;
#endif
    if (level==IPPROTO_TCP && s->type==SOCK_STREAM && option==TCP_NODELAY) return &s->nodelay;
    if (level!=SOL_SOCKET) return NULL;
    switch (option) {
    case SO_SNDBUF: return &s->send_buffer;
    case SO_RCVBUF: return &s->receive_buffer;
    case SO_SNDTIMEO: return &s->send_timeout;
    case SO_RCVTIMEO: return &s->receive_timeout;
    case SO_REUSEADDR: return &s->reuse;
    case SO_EXCLUSIVEADDRUSE: return &s->exclusive;
    case SO_RANDOMIZE_PORT: return &s->randomize_port;
    case SO_BROADCAST: return &s->broadcast;
    case SO_KEEPALIVE: return &s->keepalive;
    case SO_DONTROUTE: return &s->dont_route;
    case SO_OOBINLINE: return &s->inline_data;
    default: return NULL;
    }
}

int WINAPI setsockopt(SOCKET socket,int level,int option,const char *value,int len)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if (!value || len<4) return finish(WSAEFAULT);
    if (level==SOL_SOCKET && option==SO_LINGER) {
        __builtin_memcpy(&s->linger,value,sizeof(s->linger));
        return finish(0);
    }
    int v;
    __builtin_memcpy(&v,value,sizeof(v));
    if (level==SOL_SOCKET && option==SO_DONTLINGER) {
        s->linger=(struct linger){!v,0};
        return finish(0);
    }
    if (level==SOL_SOCKET && option==SO_DEBUG) return finish(0);
    int *target=integer_option(s,level,option);
    if (!target) return finish(WSAENOPROTOOPT);
    if (target==&s->randomize_port && s->local.sin_port) return finish(WSAEINVAL);
    if (target==&s->reuse || target==&s->exclusive) {
        if (s->local.sin_port || (v && (target==&s->reuse ? s->exclusive : s->reuse)))
            return finish(WSAEINVAL);
    }
    if (target==&s->send_buffer || target==&s->receive_buffer ||
        target==&s->send_timeout || target==&s->receive_timeout) {
        if (v<0) return finish(WSAEINVAL);
        *target=v;
        if (target==&s->receive_buffer) wake_waiters();
    } else *target=!!v;
    return finish(0);
}

int WINAPI getsockopt(SOCKET socket,int level,int option,char *value,int *len)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if (!value || !len || *len<4) return finish(WSAEFAULT);
    const void *from=integer_option(s,level,option);
    BOOL flag;
#ifdef _WIN64
    if (s->type==SOCK_STREAM && level==IPPROTO_TCP) {
        if (option==TCP_KEEPIDLE) { flag=s->keepalive_ms ? s->keepalive_ms/1000 : 7200; from=&flag; }
        if (option==TCP_KEEPINTVL) { flag=s->interval_ms ? s->interval_ms/1000 : 1; from=&flag; }
    }
#endif
    if (level==SOL_SOCKET) switch (option) {
    case SO_DEBUG: flag=FALSE; from=&flag; break;
    case SO_DONTLINGER: flag=!s->linger.l_onoff; from=&flag; break;
    case SO_ACCEPTCONN: from=&s->listening; break;
    case SO_TYPE: from=&s->type; break;
    case SO_PROTOCOL_INFOA:
    case SO_PROTOCOL_INFOW: return finish(socket_protocol_info(s,value,len,option==SO_PROTOCOL_INFOW));
    case SO_ERROR:
        if (s->host && !s->error_read) {
            s->error=host_status(s).error;
            if (s->error) s->error_read=TRUE;
        }
        from=&s->error;
        break;
    case SO_LINGER: from=&s->linger; break;
    }
    if (!from) return finish(WSAENOPROTOOPT);
    __builtin_memcpy(value,from,4);
    *len=4;
    if (from==&s->error) s->error=0;
    return finish(0);
}

#include "socket-io.h"
#ifdef _WIN64
#include "socket-events.h"
#include "socket-overlapped.h"
#endif

static char *get_fqdn(void)
{
    char *name=malloc(MAX_COMPUTERNAME_LENGTH+1);
    if (name && gethostname(name,MAX_COMPUTERNAME_LENGTH+1)) copy_description(name,"localhost");
    return name;
}

/* Wine's getaddrinfo owns the public API and error reporting. Resolve its
 * query locally when possible. All nodes, addresses and the optional
 * canonical name share a single allocation for Wine's freeaddrinfo. */
static int do_getaddrinfo(const char *node,const char *service,const struct addrinfo *hints,
                          struct addrinfo **info)
{
    const int flags=hints ? hints->ai_flags : 0;
    int family=hints ? hints->ai_family : AF_UNSPEC;
    int type=hints ? hints->ai_socktype : 0,protocol=hints ? hints->ai_protocol : 0;
    unsigned port=0;
    if (family!=AF_UNSPEC && family!=AF_INET && family!=AF_INET6) return EAI_FAMILY;
    if (type && type!=SOCK_STREAM && type!=SOCK_DGRAM) return EAI_SOCKTYPE;
    if (protocol && protocol!=IPPROTO_TCP && protocol!=IPPROTO_UDP) return EAI_SERVICE;
    if ((type==SOCK_STREAM && protocol==IPPROTO_UDP) || (type==SOCK_DGRAM && protocol==IPPROTO_TCP))
        return EAI_SERVICE;
    if (service && *service) {
        if (!(flags&AI_NUMERICSERV) && !_stricmp(service,"http")) port=80;
        else if (!(flags&AI_NUMERICSERV) && !_stricmp(service,"https")) port=443;
        else for (const char *p=service;*p;p++) {
            if (*p<'0' || *p>'9' || (port=port*10+*p-'0')>65535) return EAI_SERVICE;
        }
    }
    struct sockaddr_in6 addresses[64]={0};
    unsigned count=1;
    BOOL local=!node;
    if (node && !(flags&(AI_NUMERICHOST|AI_DNS_ONLY))) {
        char name[MAX_COMPUTERNAME_LENGTH+1];
        local=!_stricmp(node,"localhost") || (!gethostname(name,sizeof(name)) && !_stricmp(name,node));
    }
    struct sockaddr_in *ipv4=(struct sockaddr_in *)addresses;
    if (local) {
        if (family==AF_UNSPEC) family=AF_INET;
        if (node || !(flags&AI_PASSIVE)) {
            if (family==AF_INET) ipv4->sin_addr.s_addr=htonl(INADDR_LOOPBACK);
            else addresses[0].sin6_addr.s6_addr[15]=1;
        }
        addresses[0].sin6_family=family;
    } else if (family!=AF_INET6 && ((ipv4->sin_addr.s_addr=inet_addr(node))!=INADDR_NONE ||
                                   !strcmp(node,"255.255.255.255"))) {
        ipv4->sin_family=AF_INET;
#ifdef _WIN64
    } else if (family!=AF_INET && inet_pton(AF_INET6,node,&addresses[0].sin6_addr)==1) {
        addresses[0].sin6_family=AF_INET6;
        addresses[0].sin6_flowinfo=0;
#endif
    } else {
        if (!network_enabled || (flags&AI_NUMERICHOST)) return EAI_NONAME;
        size_t n=strlen(node);
        if (n>255) return EAI_NONAME;
        /* Reuse the request storage after the synchronous resolver returns. */
        memcpy(addresses,node,n);
        struct network_request request={.length=n,.family=family,.data=(UINT_PTR)addresses};
        int error=network_call(NET_RESOLVE,&request);
        if (error) return error;
        count=request.length;
        if (!count || count>ARRAYSIZE(addresses)) return EAI_NONAME;
    }
    const SIZE_T canonical=node && (flags&AI_CANONNAME) ? strlen(node)+1 : 0;
    struct addrinfo *ai=malloc(count*(sizeof(*ai)+sizeof(*addresses))+canonical);
    if (!ai) return EAI_MEMORY;
    struct sockaddr_in6 *out=(struct sockaddr_in6 *)(ai+count);
    for (unsigned i=0;i<count;i++) {
        out[i]=addresses[i];
        out[i].sin6_port=htons(port);
        family=out[i].sin6_family;
        ai[i]=(struct addrinfo){.ai_family=family,.ai_socktype=type,.ai_protocol=protocol,
            .ai_addrlen=family==AF_INET ? sizeof(*ipv4) : sizeof(*out),
            .ai_addr=(struct sockaddr *)(out+i),.ai_next=i+1<count ? ai+i+1 : NULL};
    }
    if (canonical) ai->ai_canonname=copy_description((char *)(out+count),node);
    *info=ai;
    return 0;
}

/* Legacy gethostbyname returns storage owned by Winsock, valid until the
 * next lookup on the same thread or the final WSACleanup. */
struct host_entry {
    struct host_entry *next;
    DWORD tid;
    struct hostent host;
    char name[256], *aliases[1], *list[65];
    struct in_addr addresses[64];
};
static struct host_entry *host_entries;

static void free_host_entries(void)
{
    while (host_entries) {
        struct host_entry *entry=host_entries;
        host_entries=entry->next;
        free(entry);
    }
}

struct hostent *WINAPI gethostbyname(const char *name)
{
    EnterCriticalSection(&socket_cs);
    if (!num_startup) { finish(WSANOTINITIALISED); return NULL; }
    LeaveCriticalSection(&socket_cs);
    char local[MAX_COMPUTERNAME_LENGTH+1];
    if (!name || !*name) {
        if (gethostname(local,sizeof(local))) return NULL;
        name=local;
    }
    if (strlen(name)>255) { fail(WSAHOST_NOT_FOUND); return NULL; }
    struct addrinfo *info,hints={.ai_family=AF_INET,.ai_flags=AI_CANONNAME};
    if (getaddrinfo(name,NULL,&hints,&info)) return NULL;
    DWORD tid=GetCurrentThreadId();
    EnterCriticalSection(&socket_cs);
    if (!num_startup) { freeaddrinfo(info); finish(WSANOTINITIALISED); return NULL; }
    struct host_entry *entry=host_entries;
    while (entry && entry->tid!=tid) entry=entry->next;
    if (!entry) {
        entry=malloc(sizeof(*entry));
        if (!entry) { freeaddrinfo(info); finish(WSAENOBUFS); return NULL; }
        entry->next=host_entries;
        host_entries=entry;
        entry->tid=tid;
    }
    entry->host=(struct hostent){entry->name,entry->aliases,AF_INET,sizeof(struct in_addr),entry->list};
    copy_description(entry->name,info->ai_canonname);
    entry->aliases[0]=NULL;
    unsigned n=0;
    for (struct addrinfo *ai=info;ai && n<ARRAYSIZE(entry->addresses);ai=ai->ai_next) {
        entry->addresses[n]=((struct sockaddr_in *)ai->ai_addr)->sin_addr;
        entry->list[n]=(char *)&entry->addresses[n];
        n++;
    }
    entry->list[n]=NULL;
    freeaddrinfo(info);
    LeaveCriticalSection(&socket_cs);
    return &entry->host;
}

int WINAPI GetHostNameW(WCHAR *name,int len)
{
    EnterCriticalSection(&socket_cs);
    if (!num_startup) return finish(WSANOTINITIALISED);
    LeaveCriticalSection(&socket_cs);
    if (!name || len<=0) return fail(WSAEFAULT);
    /* Query the guest DNS host label. Windows leaves the caller's buffer
     * untouched if there isn't room for the terminating wide character. */
    WCHAR wide[256];
    DWORD chars=ARRAYSIZE(wide);
    if (!GetComputerNameExW(ComputerNameDnsHostname,wide,&chars)) return fail(WSAENETDOWN);
    if ((DWORD)len<=chars) return fail(WSAEFAULT);
    memcpy(name,wide,(chars+1)*sizeof(WCHAR));
    return 0;
}

int WINAPI gethostname(char *name,int len)
{
    WCHAR wide[256];
    if (GetHostNameW(wide,ARRAYSIZE(wide))) return SOCKET_ERROR;
    if (!name || len<=0 || !WideCharToMultiByte(CP_ACP,0,wide,-1,name,len,NULL,NULL)) return fail(WSAEFAULT);
    return 0;
}
