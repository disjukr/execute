/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Process-local Winsock for the offline desktop. Socket creation, port
 * ownership and blocking waits are local. There is no host transport. */
#define WINSOCK_API_LINKAGE
#define FD_SETSIZE 256
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <limits.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define TRACE(...) ((void)0)
#define TRACE_ON(...) 0
#define ERR_(channel) TRACE
#ifndef AI_DNS_ONLY
#define AI_DNS_ONLY 0x10
#endif
#ifdef _WIN64
#define STATUS_SUCCESS 0
__declspec(dllimport) LONG WINAPI RtlIpv6StringToAddressA(const char *,const char **,IN6_ADDR *);
#endif
static char *get_fqdn(void);
static int do_getaddrinfo(const char *,const char *,const struct addrinfo *,struct addrinfo **);
static int dns_only_query(const char *node,const struct addrinfo *hints,struct addrinfo **info)
{
    /* Process-local sockets have no DNS transport. */
    return EAI_NONAME;
}
#define RtlUlongByteSwap __builtin_bswap32
#define RtlUshortByteSwap __builtin_bswap16
static unsigned num_startup;
static struct retry { DWORD tid, ip, port, tick, debt; } retries[16];
static SOCKET socket_list[256];
static const unsigned socket_list_size=ARRAYSIZE(socket_list);
static CRITICAL_SECTION socket_cs={.LockCount=-1};
static void close_endpoint(unsigned slot);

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

int WINAPI WSAStartup(WORD version,WSADATA *data)
{
    EnterCriticalSection(&socket_cs);
    int status=wine_WSAStartup(version,data);
    LeaveCriticalSection(&socket_cs);
    return status;
}

int WINAPI WSACleanup(void)
{
    EnterCriticalSection(&socket_cs);
    int status=wine_WSACleanup();
    if (!num_startup)
        for (unsigned i=0;i<ARRAYSIZE(retries);i++) retries[i].tid=0;
    LeaveCriticalSection(&socket_cs);
    return status;
}

static int fail(int error)
{
    WSASetLastError(error);
    return SOCKET_ERROR;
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
    struct sockaddr_in local, remote;
    int receive_timeout, send_timeout, receive_buffer, send_buffer;
    BOOL nonblocking, listening, shutdown_read, shutdown_write, reset;
    BOOL reuse, exclusive, broadcast, nodelay, keepalive, dont_route, inline_data;
    struct linger linger;
    struct endpoint *peer, *listener, *pending, *next;
    unsigned backlog;
    struct message *head, *tail;
    unsigned queued, packets;
};

static struct endpoint sockets[ARRAYSIZE(socket_list)];
static unsigned next_port=49152, next_serial;

/* A stack waiter is linked and checked under the socket lock, including
 * the transition into the wait. Each blocking call gets its own event, so
 * one receiver cannot consume the wakeup for a concurrent select. */
struct waiter { HANDLE event; struct waiter *next; };
static struct waiter *waiters;

static void wake_waiters(void)
{
    for (struct waiter *w=waiters;w;w=w->next) SetEvent(w->event);
}

struct timeout { DWORD start, duration; };

static struct timeout deadline(DWORD duration)
{
    return (struct timeout){duration ? GetTickCount() : 0,duration ? duration : INFINITE};
}

static int wait_for_change(struct timeout timeout)
{
    DWORD remaining=timeout.duration;
    if (remaining!=INFINITE) {
        DWORD elapsed=GetTickCount()-timeout.start;
        if (elapsed>=remaining) return WSAETIMEDOUT;
        remaining-=elapsed;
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

static int wait_endpoint(struct endpoint *s,struct timeout timeout)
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

static SOCKET open_endpoint(int af,int type,int protocol,GROUP group,DWORD flags)
{
    EnterCriticalSection(&socket_cs);
    if (!num_startup) return finish(WSANOTINITIALISED);
    if (af!=AF_INET) return finish(WSAEAFNOSUPPORT);
    if (type!=SOCK_STREAM && type!=SOCK_DGRAM) return finish(WSAESOCKTNOSUPPORT);
    if (protocol && protocol!=(type==SOCK_STREAM ? IPPROTO_TCP : IPPROTO_UDP))
        return finish(WSAEPROTONOSUPPORT);
    if (group || (flags&~(WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT))) return finish(WSAEINVAL);
    struct endpoint *s=create_endpoint(type);
    if (!s) return finish(WSAEMFILE);
    SOCKET socket=s->socket;
    LeaveCriticalSection(&socket_cs);
    return socket;
}

SOCKET WINAPI WSASocketW(int af,int type,int protocol,WSAPROTOCOL_INFOW *info,GROUP group,DWORD flags)
{
    if (info) return fail(WSAEOPNOTSUPP);
    return open_endpoint(af,type,protocol,group,flags);
}

SOCKET WINAPI WSASocketA(int af,int type,int protocol,WSAPROTOCOL_INFOA *info,GROUP group,DWORD flags)
{
    if (info) return fail(WSAEOPNOTSUPP);
    return open_endpoint(af,type,protocol,group,flags);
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

static int check_address(const struct sockaddr *address,int length)
{
    if (!address || length<(int)sizeof(struct sockaddr_in)) return WSAEFAULT;
    return address->sa_family==AF_INET ? 0 : WSAEAFNOSUPPORT;
}

static int write_address(struct sockaddr *out,int *len,const struct sockaddr_in *address)
{
    if (!out || !len || *len<(int)sizeof(*address)) return WSAEFAULT;
    __builtin_memcpy(out,address,sizeof(*address));
    *len=sizeof(*address);
    return 0;
}

static int bind_address(struct endpoint *s,const struct sockaddr_in *address)
{
    if (s->local.sin_port) return WSAEINVAL;
    ULONG ip=address->sin_addr.s_addr;
    if (ip!=INADDR_ANY && !loopback(ip)) return WSAEADDRNOTAVAIL;
    for (unsigned round=0;round<16384;round++) {
        USHORT port=address->sin_port;
        if (!port) {
            port=htons(next_port++);
            if (next_port>65535) next_port=49152;
        }
        unsigned i;
        for (i=0;i<socket_list_size;i++) {
            struct endpoint *other=sockets+i;
            if (!socket_list[i] || other->type!=s->type || other->local.sin_port!=port) continue;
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
    int error=check_address(address,length);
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
    return finish(s->remote.sin_port ? write_address(address,length,&s->remote) : WSAENOTCONN);
}

int WINAPI listen(SOCKET socket,int backlog)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if (s->type!=SOCK_STREAM) return finish(WSAEOPNOTSUPP);
    if (!s->local.sin_port) return finish(WSAEINVAL);
    if (s->remote.sin_port) return finish(WSAEISCONN);
    s->listening=TRUE;
    s->backlog=backlog<0 || (unsigned)backlog>socket_list_size ? socket_list_size : backlog ? backlog : 1;
    return finish(0);
}

static int bind_implicit(struct endpoint *s)
{
    const struct sockaddr_in local={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    return s->local.sin_port ? 0 : bind_address(s,&local);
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
        if (!socket_list[i] || s->type!=type || s->local.sin_port!=dest->sin_port ||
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
    struct timeout timeout=deadline(s->receive_timeout);
    while (!s->pending) {
        int error=wait_endpoint(s,timeout);
        if (error) return finish(error);
    }
    struct endpoint *child=s->pending;
    if (address && write_address(address,length,&child->remote)) return finish(WSAEFAULT);
    s->pending=child->next;
    child->listener=child->next=NULL;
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

int WINAPI connect(SOCKET socket,const struct sockaddr *address,int length)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    int error=check_address(address,length);
    if (error) return finish(error);
    const struct sockaddr_in *dest=(const struct sockaddr_in *)address;
    if (s->listening || !dest->sin_port) return finish(WSAEINVAL);
    if (s->type==SOCK_STREAM && s->remote.sin_port) return finish(WSAEISCONN);
    if (!loopback(dest->sin_addr.s_addr)) return unreachable(s,dest);
    if ((error=bind_implicit(s))) return finish(error);
    if (s->type==SOCK_DGRAM) {
        s->remote=*dest;
        return finish(0);
    }
    error=queue_connection(s,dest);
    s->error=s->nonblocking ? error : 0;
    wake_waiters();
    return finish(s->nonblocking ? WSAEWOULDBLOCK : error);
}

int WINAPI shutdown(SOCKET socket,int how)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if ((unsigned)how>SD_BOTH) return finish(WSAEINVAL);
    if (!s->remote.sin_port) return finish(WSAENOTCONN);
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
    case FIONBIO: s->nonblocking=!!*value; break;
    case FIONREAD: *value=s->queued; break;
    default: return finish(WSAEINVAL);
    }
    return finish(0);
}

static int *integer_option(struct endpoint *s,int level,int option)
{
    if (level==IPPROTO_TCP && s->type==SOCK_STREAM && option==TCP_NODELAY) return &s->nodelay;
    if (level!=SOL_SOCKET) return NULL;
    switch (option) {
    case SO_SNDBUF: return &s->send_buffer;
    case SO_RCVBUF: return &s->receive_buffer;
    case SO_SNDTIMEO: return &s->send_timeout;
    case SO_RCVTIMEO: return &s->receive_timeout;
    case SO_REUSEADDR: return &s->reuse;
    case SO_EXCLUSIVEADDRUSE: return &s->exclusive;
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
    if (level==SOL_SOCKET) switch (option) {
    case SO_DEBUG: flag=FALSE; from=&flag; break;
    case SO_DONTLINGER: flag=!s->linger.l_onoff; from=&flag; break;
    case SO_ACCEPTCONN: from=&s->listening; break;
    case SO_TYPE: from=&s->type; break;
    case SO_ERROR: from=&s->error; break;
    case SO_LINGER: from=&s->linger; break;
    }
    if (!from) return finish(WSAENOPROTOOPT);
    __builtin_memcpy(value,from,4);
    *len=4;
    if (from==&s->error) s->error=0;
    return finish(0);
}

#include "socket-io.h"

static char *get_fqdn(void)
{
    char *name=malloc(MAX_COMPUTERNAME_LENGTH+1);
    if (name && gethostname(name,MAX_COMPUTERNAME_LENGTH+1)) copy_description(name,"localhost");
    return name;
}

/* Wine's getaddrinfo owns the public API and error reporting. Resolve its
 * query in the same offline namespace as open_endpoint. A single allocation
 * holds the result, address and optional canonical name for freeaddrinfo. */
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
    struct sockaddr_in ipv4={.sin_family=AF_INET,.sin_port=htons(port)};
    struct sockaddr_in6 ipv6={.sin6_family=AF_INET6,.sin6_port=htons(port)};
    BOOL local=!node;
    if (node && !(flags&AI_NUMERICHOST)) {
        char name[MAX_COMPUTERNAME_LENGTH+1];
        local=!_stricmp(node,"localhost") || (!gethostname(name,sizeof(name)) && !_stricmp(name,node));
    }
    if (local) {
        if (family==AF_UNSPEC) family=AF_INET;
        if (node || !(flags&AI_PASSIVE)) {
            ipv4.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
            ipv6.sin6_addr.s6_addr[15]=1;
        }
    } else {
#ifdef _WIN64
        if (family!=AF_INET && inet_pton(AF_INET6,node,&ipv6.sin6_addr)==1) family=AF_INET6;
        else
#endif
        {
            if (family==AF_INET6) return EAI_NONAME;
            ipv4.sin_addr.s_addr=inet_addr(node);
            if (ipv4.sin_addr.s_addr==INADDR_NONE && strcmp(node,"255.255.255.255")) return EAI_NONAME;
            family=AF_INET;
        }
    }
    const SIZE_T length=family==AF_INET ? sizeof(ipv4) : sizeof(ipv6);
    const SIZE_T canonical=node && (flags&AI_CANONNAME) ? strlen(node)+1 : 0;
    struct addrinfo *ai=malloc(sizeof(*ai)+length+canonical);
    if (!ai) return EAI_MEMORY;
    *ai=(struct addrinfo){.ai_family=family,.ai_socktype=type,.ai_protocol=protocol,
        .ai_addrlen=length,.ai_addr=(struct sockaddr *)(ai+1)};
    if (family==AF_INET) *(struct sockaddr_in *)ai->ai_addr=ipv4;
    else *(struct sockaddr_in6 *)ai->ai_addr=ipv6;
    if (canonical) ai->ai_canonname=copy_description((char *)ai->ai_addr+length,node);
    *info=ai;
    return 0;
}

struct hostent *WINAPI gethostbyname(const char *name)
{
    EnterCriticalSection(&socket_cs);
    finish(num_startup ? WSAENETDOWN : WSANOTINITIALISED);
    return NULL;
}
int WINAPI gethostname(char *name,int len)
{
    EnterCriticalSection(&socket_cs);
    if (!num_startup) return finish(WSANOTINITIALISED);
    LeaveCriticalSection(&socket_cs);
    if (!name || len<=0) return fail(WSAEFAULT);
    WCHAR wide[MAX_COMPUTERNAME_LENGTH+1];
    DWORD chars=MAX_COMPUTERNAME_LENGTH+1;
    if (!GetComputerNameW(wide,&chars)) return fail(WSAENETDOWN);
    if (!WideCharToMultiByte(CP_ACP,0,wide,-1,name,len,NULL,NULL)) return fail(WSAEFAULT);
    return 0;
}
