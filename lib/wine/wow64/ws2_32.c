/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Process-local Winsock for the offline desktop. Socket creation, port
 * ownership and blocking waits are local. There is no host transport. */
#define WINSOCK_API_LINKAGE
#include <winsock2.h>
#include <windows.h>
#include <ctype.h>
#include <stdlib.h>

#define TRACE(...) ((void)0)
#define RtlUlongByteSwap __builtin_bswap32
#define RtlUshortByteSwap __builtin_bswap16
static unsigned num_startup;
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
#include "wine-winsock32.inc"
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

struct endpoint {
    SOCKET socket;
    int type, error;
    struct sockaddr_in local, remote;
    int receive_timeout, send_timeout, receive_buffer, send_buffer;
    BOOL nonblocking, listening, shutdown_read, shutdown_write;
    BOOL reuse, exclusive, broadcast, nodelay, keepalive, dont_route, inline_data;
    struct linger linger;
};

static struct endpoint sockets[ARRAYSIZE(socket_list)];
static unsigned next_port=49152;

static struct endpoint *lookup(SOCKET socket)
{
    if (socket)
        for (unsigned i=0;i<socket_list_size;i++)
            if (socket_list[i]==socket) return sockets+i;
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
        *s=(struct endpoint){.socket=socket_list[i],.type=type,
            .receive_buffer=65536,.send_buffer=65536,.local.sin_family=AF_INET};
        return s;
    }
    return NULL;
}

static void close_endpoint(unsigned slot)
{
    CloseHandle((HANDLE)socket_list[slot]);
    socket_list[slot]=0;
}

static SOCKET open_endpoint(int af,int type,int protocol,GROUP group,DWORD flags)
{
    if (!num_startup) return fail(WSANOTINITIALISED);
    if (af!=AF_INET) return fail(WSAEAFNOSUPPORT);
    if (type!=SOCK_STREAM && type!=SOCK_DGRAM) return fail(WSAESOCKTNOSUPPORT);
    if (protocol && protocol!=(type==SOCK_STREAM ? IPPROTO_TCP : IPPROTO_UDP))
        return fail(WSAEPROTONOSUPPORT);
    if (group || (flags&~(WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT))) return fail(WSAEINVAL);
    EnterCriticalSection(&socket_cs);
    if (!num_startup) return finish(WSANOTINITIALISED);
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
    return finish(0);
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
    if (!loopback(dest->sin_addr.s_addr)) return finish(WSAENETUNREACH);
    if (!s->local.sin_port) {
        const struct sockaddr_in local={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
        if ((error=bind_address(s,&local))) return finish(error);
    }
    if (s->type==SOCK_STREAM) return finish(WSAECONNREFUSED);
    s->remote=*dest;
    return finish(0);
}

int WINAPI shutdown(SOCKET socket,int how)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if ((unsigned)how>SD_BOTH) return finish(WSAEINVAL);
    if (!s->remote.sin_port) return finish(WSAENOTCONN);
    if (how!=SD_SEND) s->shutdown_read=TRUE;
    if (how!=SD_RECEIVE) s->shutdown_write=TRUE;
    return finish(0);
}

int WINAPI ioctlsocket(SOCKET socket,LONG cmd,ULONG *value)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if (!value) return finish(WSAEFAULT);
    switch ((ULONG)cmd) {
    case FIONBIO: s->nonblocking=!!*value; break;
    case FIONREAD: *value=0; break;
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
    int *target=integer_option(s,level,option);
    if (!target) return finish(WSAENOPROTOOPT);
    int v;
    __builtin_memcpy(&v,value,sizeof(v));
    if (target==&s->reuse || target==&s->exclusive) {
        if (s->local.sin_port || (v && (target==&s->reuse ? s->exclusive : s->reuse)))
            return finish(WSAEINVAL);
    }
    if (target==&s->send_buffer || target==&s->receive_buffer ||
        target==&s->send_timeout || target==&s->receive_timeout) {
        if (v<0) return finish(WSAEINVAL);
        *target=v;
    } else *target=!!v;
    return finish(0);
}

int WINAPI getsockopt(SOCKET socket,int level,int option,char *value,int *len)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if (!value || !len || *len<4) return finish(WSAEFAULT);
    const void *from=integer_option(s,level,option);
    if (level==SOL_SOCKET) switch (option) {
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

struct hostent *WINAPI gethostbyname(const char *name)
{
    fail(num_startup ? WSAENETDOWN : WSANOTINITIALISED);
    return NULL;
}
int WINAPI gethostname(char *name,int len)
{
    if (!num_startup) return fail(WSANOTINITIALISED);
    if (!name || len<=0) return fail(WSAEFAULT);
    WCHAR wide[MAX_COMPUTERNAME_LENGTH+1];
    DWORD chars=MAX_COMPUTERNAME_LENGTH+1;
    if (!GetComputerNameW(wide,&chars)) return fail(WSAENETDOWN);
    if (!WideCharToMultiByte(CP_ACP,0,wide,-1,name,len,NULL,NULL)) return fail(WSAEFAULT);
    return 0;
}
