/* Run unchanged through both guest ABIs against a deterministic test adapter. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

static void check_tcp(struct sockaddr_in *dest)
{
    SOCKET s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    ULONG on=1,available=0;
    int error=-1,size=sizeof(error);
    fd_set read,write,except;
    read.fd_count=write.fd_count=except.fd_count=1;
    read.fd_array[0]=write.fd_array[0]=except.fd_array[0]=s;
    struct timeval timeout={4,0};
    if (s==INVALID_SOCKET || ioctlsocket(s,FIONBIO,&on)) ExitProcess(10);
    if (connect(s,(struct sockaddr *)dest,sizeof(*dest))!=SOCKET_ERROR ||
        WSAGetLastError()!=WSAEWOULDBLOCK) ExitProcess(11);
    if (select(0,NULL,&write,&except,&timeout)!=1 || write.fd_count!=1 || except.fd_count ||
        getsockopt(s,SOL_SOCKET,SO_ERROR,(char *)&error,&size) || error) ExitProcess(12);
    char first[3],last[2];
    WSABUF tx[]={{2,"he"},{3,"llo"}},rx[]={{3,first},{2,last}};
    DWORD sent,got,flags=0;
    if (recv(s,first,1,0)!=SOCKET_ERROR || WSAGetLastError()!=WSAEWOULDBLOCK) ExitProcess(13);
    if (WSASend(s,tx,2,&sent,0,NULL,NULL) || sent!=5 || shutdown(s,SD_SEND)) ExitProcess(14);
    if (send(s,"!",1,0)!=SOCKET_ERROR || WSAGetLastError()!=WSAESHUTDOWN) ExitProcess(15);
    if (select(0,&read,NULL,NULL,&timeout)!=1 || ioctlsocket(s,FIONREAD,&available) || available!=5 ||
        recv(s,first,2,MSG_PEEK)!=2 || first[0]!='h' || first[1]!='e') ExitProcess(16);
    if (WSARecv(s,rx,2,&got,&flags,NULL,NULL) || got!=5 || first[2]!='l' || last[1]!='o') ExitProcess(17);
    on=0;
    if (ioctlsocket(s,FIONBIO,&on) || recv(s,first,2,0) || closesocket(s)) ExitProcess(18);
    dest->sin_port=htons(81);
    s=socket(AF_INET,SOCK_STREAM,0);
    write.fd_count=except.fd_count=1;
    write.fd_array[0]=except.fd_array[0]=s;
    on=1;
    if (ioctlsocket(s,FIONBIO,&on) || connect(s,(struct sockaddr *)dest,sizeof(*dest))!=SOCKET_ERROR ||
        WSAGetLastError()!=WSAEWOULDBLOCK) ExitProcess(19);
    if (select(0,NULL,&write,&except,&timeout)!=1 || !except.fd_count || write.fd_count ||
        getsockopt(s,SOL_SOCKET,SO_ERROR,(char *)&error,&size) || error!=WSAECONNREFUSED) ExitProcess(20);
    if (getsockopt(s,SOL_SOCKET,SO_ERROR,(char *)&error,&size) || error || closesocket(s)) ExitProcess(21);
}

static void check_udp(struct sockaddr_in6 *dest)
{
    SOCKET s=socket(AF_INET6,SOCK_DGRAM,0);
    struct sockaddr_in6 from;
    int length=sizeof(from),ms=3000;
    char bytes[8];
    if (s==INVALID_SOCKET || setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,(const char *)&ms,4)) ExitProcess(30);
    if (sendto(s,"HELLO",5,0,(struct sockaddr *)dest,sizeof(*dest))!=5) ExitProcess(31);
    if (recvfrom(s,bytes,sizeof(bytes),MSG_PEEK,(struct sockaddr *)&from,&length)!=5 ||
        bytes[0]!='H' || bytes[4]!='O' || length!=sizeof(from) || from.sin6_family!=AF_INET6 ||
        from.sin6_addr.s6_addr[15]!=9 || from.sin6_port!=htons(80) || from.sin6_scope_id!=3) ExitProcess(32);
    if (recv(s,bytes,2,0)!=SOCKET_ERROR || WSAGetLastError()!=WSAEMSGSIZE || bytes[1]!='E') ExitProcess(33);
    if (connect(s,(struct sockaddr *)dest,sizeof(*dest)) || send(s,"",0,0) || recv(s,bytes,8,0)) ExitProcess(34);
    if (send(s,"1234567",7,0)!=SOCKET_ERROR || WSAGetLastError()!=WSAEMSGSIZE || closesocket(s)) ExitProcess(35);
}

void start(void)
{
    WSADATA data;
    struct addrinfo hints={.ai_flags=AI_CANONNAME},*info;
    if (WSAStartup(MAKEWORD(2,2),&data)) ExitProcess(1);
    if (getaddrinfo("echo.test","http",&hints,&info) || !info || !info->ai_canonname ||
        info->ai_family!=AF_INET || !info->ai_next || info->ai_next->ai_family!=AF_INET6 ||
        info->ai_next->ai_next) ExitProcess(2);
    struct hostent *host=gethostbyname("echo.test");
    if (!host || !host->h_addr_list[0] || host->h_addr_list[1] ||
        *(ULONG *)host->h_addr_list[0]!=inet_addr("192.0.2.8")) ExitProcess(3);
    check_tcp((struct sockaddr_in *)info->ai_addr);
    check_udp((struct sockaddr_in6 *)info->ai_next->ai_addr);
    freeaddrinfo(info);
    hints.ai_flags=AI_NUMERICHOST;
    if (getaddrinfo("echo.test",NULL,&hints,&info)!=EAI_NONAME || info) ExitProcess(4);
    if (WSACleanup()) ExitProcess(5);
    ExitProcess(42);
}
