/* Run unchanged through both guest ABIs against a deterministic test adapter. */
#ifndef _WIN64
#define _USE_32BIT_TIME_T
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "winsock-catalog.h"
#ifdef _WIN64
#include <mstcpip.h>
/* These Windows 8 entry points are missing from MinGW's ws2tcpip.h. */
int WSAAPI GetAddrInfoExOverlappedResult(OVERLAPPED *);
int WSAAPI GetAddrInfoExCancel(HANDLE *);
static HANDLE resolver_done;
static DWORD resolver_status;
static WSAOVERLAPPED *resolver_op;
static void CALLBACK query_complete(DWORD status,DWORD bytes,WSAOVERLAPPED *op)
{
    resolver_status=status;
    resolver_op=op;
    SetEvent(resolver_done);
}

static void check_wide_resolver(void)
{
    ADDRINFOW *standard=NULL,hints={.ai_flags=AI_CANONNAME,.ai_socktype=SOCK_STREAM};
    ADDRINFOEXW *answer=NULL,extended={.ai_family=AF_INET,.ai_socktype=SOCK_STREAM};
    HANDLE token=NULL;
    OVERLAPPED op={0};
    struct timeval deadline={.tv_usec=40000},long_deadline={.tv_sec=10};
    if (GetAddrInfoW(L"echo.test",L"https",&hints,&standard) || !standard ||
        !standard->ai_canonname || standard->ai_canonname[0]!='e' ||
        standard->ai_family!=AF_INET || !standard->ai_next || standard->ai_next->ai_family!=AF_INET6 ||
        standard->ai_next->ai_next || ((SOCKADDR_IN *)standard->ai_addr)->sin_port!=htons(443))
        ExitProcess(81);
    FreeAddrInfoW(standard);
    if (GetAddrInfoExW(L"127.0.0.1",L"80",NS_ALL,NULL,&extended,&answer,NULL,NULL,NULL,NULL) ||
        !answer || answer->ai_next || answer->ai_addrlen!=sizeof(SOCKADDR_IN) ||
        ((SOCKADDR_IN *)answer->ai_addr)->sin_addr.s_addr!=htonl(INADDR_LOOPBACK)) ExitProcess(82);
    FreeAddrInfoExW(answer);

    resolver_done=CreateEventW(NULL,TRUE,FALSE,NULL);
    op.hEvent=resolver_done;
    if (!resolver_done || GetAddrInfoExW(L"echo.test",NULL,NS_DNS,NULL,&extended,&answer,NULL,
        &op,query_complete,NULL)!=WSAEINVAL) ExitProcess(83);
    WCHAR name[]=L"echo.test";
    if (GetAddrInfoExW(name,NULL,NS_DNS,NULL,&extended,&answer,NULL,&op,NULL,&token)!=WSA_IO_PENDING ||
        WSAGetLastError()!=WSA_IO_PENDING || !token) ExitProcess(84);
    name[0]='!';
    if (WaitForSingleObject(resolver_done,3000) || GetAddrInfoExOverlappedResult(&op) ||
        op.Pointer!=&answer || !answer || answer->ai_next ||
        ((SOCKADDR_IN *)answer->ai_addr)->sin_addr.s_addr!=inet_addr("192.0.2.8") ||
        GetAddrInfoExCancel(&token)!=WSA_INVALID_HANDLE) ExitProcess(85);
    FreeAddrInfoExW(answer);

    ResetEvent(resolver_done);
    op.hEvent=NULL;
    if (GetAddrInfoExW(L"echo.test",NULL,NS_DNS,NULL,NULL,&answer,NULL,&op,query_complete,NULL)!=WSA_IO_PENDING ||
        WaitForSingleObject(resolver_done,3000) || resolver_status || resolver_op!=(WSAOVERLAPPED *)&op ||
        !answer || !answer->ai_next || op.Pointer!=&answer) ExitProcess(86);
    FreeAddrInfoExW(answer);
    op.hEvent=resolver_done;
    if (GetAddrInfoExW(L"slow.test",NULL,NS_DNS,NULL,NULL,&answer,NULL,&op,NULL,&token)!=WSA_IO_PENDING ||
        GetAddrInfoExCancel(&token) || WaitForSingleObject(resolver_done,0) ||
        GetAddrInfoExOverlappedResult(&op)!=WSA_E_CANCELLED || answer ||
        GetAddrInfoExCancel(&token)!=WSA_INVALID_HANDLE) ExitProcess(87);
    if (GetAddrInfoExW(L"slow.test",NULL,NS_DNS,NULL,NULL,&answer,&deadline,&op,NULL,&token)!=WSA_IO_PENDING ||
        WaitForSingleObject(resolver_done,3000) || GetAddrInfoExOverlappedResult(&op)!=WSAETIMEDOUT ||
        answer || GetAddrInfoExCancel(&token)!=WSA_INVALID_HANDLE) ExitProcess(88);
    ResetEvent(resolver_done);
    Sleep(500);
    if (WaitForSingleObject(resolver_done,0)!=WAIT_TIMEOUT || answer ||
        GetAddrInfoExOverlappedResult(&op)!=WSAETIMEDOUT) ExitProcess(89);
    if (GetAddrInfoExW(L"slow.test",NULL,NS_DNS,NULL,NULL,&answer,&deadline,NULL,NULL,NULL)!=WSAETIMEDOUT ||
        answer) ExitProcess(90);
    /* A timed request that completes before its deadline still owns
     * its answer, including after a timeout reused the same OVERLAPPED. */
    if (GetAddrInfoExW(L"127.0.0.1",NULL,NS_ALL,NULL,&extended,&answer,&long_deadline,&op,NULL,&token)!=WSA_IO_PENDING ||
        WaitForSingleObject(resolver_done,10000) || GetAddrInfoExOverlappedResult(&op) ||
        !answer || ((SOCKADDR_IN *)answer->ai_addr)->sin_addr.s_addr!=htonl(INADDR_LOOPBACK) ||
        GetAddrInfoExCancel(&token)!=WSA_INVALID_HANDLE) ExitProcess(94);
    FreeAddrInfoExW(answer);
    CloseHandle(resolver_done);
}

static void check_resolver_cleanup(void)
{
    ADDRINFOEXW *answer=NULL;
    HANDLE token=NULL;
    OVERLAPPED op={.hEvent=CreateEventW(NULL,TRUE,FALSE,NULL)};
    if (!op.hEvent ||
        GetAddrInfoExW(L"slow.test",NULL,NS_DNS,NULL,NULL,&answer,NULL,&op,NULL,&token)!=WSA_IO_PENDING)
        ExitProcess(91);
    Sleep(30);
    if (WSACleanup() || WaitForSingleObject(op.hEvent,500)!=WAIT_TIMEOUT ||
        GetAddrInfoExOverlappedResult(&op)!=WSA_OPERATION_ABORTED || answer ||
        GetAddrInfoExCancel(&token)!=WSA_INVALID_HANDLE) ExitProcess(92);
    if (GetAddrInfoExW(L"echo.test",NULL,NS_DNS,NULL,NULL,&answer,NULL,NULL,NULL,NULL)!=WSANOTINITIALISED)
        ExitProcess(93);
    CloseHandle(op.hEvent);
}
#endif

#include <iphlpapi.h>

static void check_interfaces(void)
{
    ULONG size=0,needed=FIELD_OFFSET(IP_INTERFACE_INFO,Adapter)+2*sizeof(IP_ADAPTER_INDEX_MAP);
    if (GetInterfaceInfo(NULL,NULL)!=ERROR_INVALID_PARAMETER ||
        GetInterfaceInfo(NULL,&size)!=ERROR_INSUFFICIENT_BUFFER || size!=needed) ExitProcess(191);
    IP_INTERFACE_INFO *info=HeapAlloc(GetProcessHeap(),0,needed+1);
    if (!info) ExitProcess(192);
    info->NumAdapters=-1;
    ((BYTE *)info)[needed]=0xa5;
    --size;
    if (GetInterfaceInfo(info,&size)!=ERROR_INSUFFICIENT_BUFFER || size!=needed ||
        info->NumAdapters!=-1 || GetInterfaceInfo(info,&size) || info->NumAdapters!=2 ||
        ((BYTE *)info)[needed]!=0xa5) ExitProcess(193);
    const WCHAR *names[]={L"\\DEVICE\\TCPIP_eth0",L"\\DEVICE\\TCPIP_wifi"};
    for (unsigned i=0;i<2;i++) {
        if (info->Adapter[i].Index!=(i ? 9 : 7)) ExitProcess(194);
        for (unsigned j=0;;j++) {
            if (info->Adapter[i].Name[j]!=names[i][j]) ExitProcess(195);
            if (!names[i][j]) break;
        }
    }
    HeapFree(GetProcessHeap(),0,info);
}

static BOOL is_address(SOCKET_ADDRESS addr,const char *expected)
{
    SOCKADDR_IN *v4=(SOCKADDR_IN *)addr.lpSockaddr;
    return addr.iSockaddrLength==sizeof(*v4) && v4 && v4->sin_family==AF_INET &&
           !v4->sin_port && v4->sin_addr.s_addr==inet_addr(expected);
}

static void check_addresses(void)
{
    ULONG flags=GAA_FLAG_SKIP_DNS_SERVER|GAA_FLAG_INCLUDE_PREFIX|GAA_FLAG_INCLUDE_GATEWAYS;
    ULONG size=0,needed,count=0,seen=0;
    IP_ADAPTER_ADDRESSES *list,*aa;
    if (GetAdaptersAddresses(AF_INET6,0,NULL,NULL,&size)!=ERROR_NO_DATA ||
        GetAdaptersAddresses(AF_UNSPEC,flags,NULL,NULL,&size)!=ERROR_BUFFER_OVERFLOW ||
        size<3*sizeof(*list)) ExitProcess(51);
    needed=size;
    list=HeapAlloc(GetProcessHeap(),0,size+1);
    if (!list) ExitProcess(52);
    list->Length=0xfeedface;
    ((BYTE *)list)[size--]=0xa5;
    if (GetAdaptersAddresses(AF_UNSPEC,flags,NULL,list,&size)!=ERROR_BUFFER_OVERFLOW ||
        size!=needed || list->Length!=0xfeedface) ExitProcess(53);
    if (GetAdaptersAddresses(AF_UNSPEC,flags,NULL,list,&size) || ((BYTE *)list)[needed]!=0xa5)
        ExitProcess(54);
    for (aa=list;aa;aa=aa->Next)
    {
        IP_ADAPTER_UNICAST_ADDRESS *first=aa->FirstUnicastAddress;
        if (++count>3 || aa<list || (BYTE *)(aa+1)>(BYTE *)list+needed ||
            aa->Length!=sizeof(*aa) || !aa->AdapterName || !aa->FriendlyName ||
            !aa->Description || !aa->DnsSuffix || aa->FirstDnsServerAddress) ExitProcess(55);
        if (aa->IfIndex==1 && aa->IfType==24 && first && is_address(first->Address,"127.0.0.1"))
            seen|=1;
        if (aa->IfIndex==7 && aa->IfType==6)
        {
            if (aa->OperStatus!=IfOperStatusUp || !aa->Dhcpv4Enabled || !aa->Ipv4Enabled || aa->PhysicalAddressLength!=6 ||
                aa->PhysicalAddress[5]!=1 || aa->AdapterName[3]!='0' || aa->FriendlyName[3]!=L'0' ||
                aa->Description[0]!=L'E' || !first || !first->Next || first->Next->Next ||
                !is_address(first->Address,"192.0.2.8") || !is_address(first->Next->Address,"192.0.2.9") ||
                first->OnLinkPrefixLength!=24 || !aa->FirstPrefix || aa->FirstPrefix->PrefixLength!=24 ||
                !is_address(aa->FirstPrefix->Address,"192.0.2.0") || !aa->FirstGatewayAddress ||
                !is_address(aa->FirstGatewayAddress->Address,"192.0.2.1")) ExitProcess(56);
            seen|=2;
        }
        if (aa->IfIndex==9 && aa->IfType==71 && aa->OperStatus==IfOperStatusDown && !first && !aa->PhysicalAddressLength) seen|=4;
    }
    if (seen!=7) ExitProcess(57);
    DWORD route=0;
    struct sockaddr_in destination={.sin_family=AF_INET};
    destination.sin_addr.s_addr=inet_addr("192.0.2.122");
    if (GetBestInterfaceEx(NULL,&route)!=ERROR_INVALID_PARAMETER ||
        GetBestInterfaceEx((struct sockaddr *)&destination,&route) || route!=7 ||
        GetBestInterface(inet_addr("127.0.0.1"),&route) || route!=1 ||
        GetBestInterface(inet_addr("203.0.113.1"),&route) || route!=7) ExitProcess(98);
    flags=GAA_FLAG_SKIP_UNICAST|GAA_FLAG_SKIP_FRIENDLY_NAME|GAA_FLAG_SKIP_DNS_SERVER;
    if (GetAdaptersAddresses(AF_INET,flags,NULL,list,&size)) ExitProcess(58);
    for (aa=list;aa;aa=aa->Next)
        if (aa->FirstUnicastAddress || aa->FriendlyName || aa->FirstGatewayAddress || aa->FirstPrefix)
            ExitProcess(59);
    HeapFree(GetProcessHeap(),0,list);
}

static void check_adapters(void)
{
    ULONG size=0,needed=2*sizeof(IP_ADAPTER_INFO)+sizeof(IP_ADDR_STRING);
    IP_ADAPTER_INFO *list,*wifi;
    IP_ADDR_STRING *second;
    if (GetAdaptersInfo(NULL,NULL)!=ERROR_INVALID_PARAMETER) ExitProcess(41);
    if (GetAdaptersInfo(NULL,&size)!=ERROR_BUFFER_OVERFLOW || size!=needed) ExitProcess(49);
    list=HeapAlloc(GetProcessHeap(),0,size);
    if (!list) ExitProcess(43);
    size--;
    if (GetAdaptersInfo(list,&size)!=ERROR_BUFFER_OVERFLOW || size!=needed) ExitProcess(44);
    if (GetAdaptersInfo(list,&size) || !(wifi=list->Next) || wifi->Next) ExitProcess(45);
    if (list->Index!=7 || list->Type!=6 || list->AdapterName[3]!='0' || list->AdapterName[4] ||
        list->Description[0]!='E' || list->AddressLength!=6 || list->Address[5]!=1 ||
        !list->DhcpEnabled || inet_addr(list->DhcpServer.IpAddress.String)!=inet_addr("192.0.2.2") ||
        inet_addr(list->GatewayList.IpAddress.String)!=inet_addr("192.0.2.1")) ExitProcess(46);
    if (!(second=list->IpAddressList.Next) || second->Next ||
        inet_addr(list->IpAddressList.IpAddress.String)!=inet_addr("192.0.2.8") ||
        inet_addr(second->IpAddress.String)!=inet_addr("192.0.2.9") ||
        inet_addr(second->IpMask.String)!=inet_addr("255.255.255.0")) ExitProcess(47);
    if (wifi->Index!=9 || wifi->Type!=71 || wifi->AddressLength || wifi->IpAddressList.Next ||
        inet_addr(wifi->IpAddressList.IpAddress.String)) ExitProcess(48);
    HeapFree(GetProcessHeap(),0,list);
}

#ifdef _WIN64
static void check_events(struct sockaddr_in *dest)
{
    SOCKET s=WSASocketW(AF_INET,SOCK_STREAM,IPPROTO_TCP,NULL,0,WSA_FLAG_OVERLAPPED);
    WSAEVENT event=WSACreateEvent();
    WSANETWORKEVENTS events;
    struct tcp_keepalive keep={1,30000,2000};
    DWORD bytes=1,flags=0;
    int enabled=0,len=sizeof(enabled);
    if (s==INVALID_SOCKET || !event ||
        WSAIoctl(s,SIO_KEEPALIVE_VALS,&keep,sizeof(keep),NULL,0,&bytes,NULL,NULL) || bytes ||
        getsockopt(s,SOL_SOCKET,SO_KEEPALIVE,(char *)&enabled,&len) || !enabled) ExitProcess(50);
    if (WSAEventSelect(s,event,FD_CONNECT|FD_CLOSE) ||
        connect(s,(struct sockaddr *)dest,sizeof(*dest))!=SOCKET_ERROR ||
        WSAGetLastError()!=WSAEWOULDBLOCK || WaitForSingleObject(event,4000)!=WAIT_OBJECT_0 ||
        WSAEnumNetworkEvents(s,event,&events) || events.lNetworkEvents!=FD_CONNECT ||
        events.iErrorCode[FD_CONNECT_BIT]) ExitProcess(51);
    if (WaitForSingleObject(event,0)!=WAIT_TIMEOUT || WSAEnumNetworkEvents(s,event,&events) ||
        events.lNetworkEvents || WSAEventSelect(s,NULL,0)) ExitProcess(52);
    WSAOVERLAPPED rx={.hEvent=WSACreateEvent()},tx={.hEvent=WSACreateEvent()};
    char data[5];
    WSABUF recv_buf[]={{3,data},{2,data+3}},send_buf[]={{2,"he"},{3,"llo"}};
    if (!rx.hEvent || !tx.hEvent || !SetEvent(rx.hEvent) ||
        WSARecv(s,recv_buf,2,NULL,&flags,&rx,NULL)!=SOCKET_ERROR || WSAGetLastError()!=WSA_IO_PENDING ||
        WaitForSingleObject(rx.hEvent,0)!=WAIT_TIMEOUT || WSAGetOverlappedResult(s,&rx,&bytes,FALSE,&flags) ||
        WSAGetLastError()!=WSA_IO_INCOMPLETE) ExitProcess(53);
    /* A pending receive must have captured both descriptors. */
    recv_buf[1].buf=NULL;
    int result=WSASend(s,send_buf,2,NULL,0,&tx,NULL);
    if ((result && WSAGetLastError()!=WSA_IO_PENDING) ||
        WaitForSingleObject(tx.hEvent,4000)!=WAIT_OBJECT_0 ||
        !WSAGetOverlappedResult(s,&tx,&bytes,FALSE,&flags) || bytes!=5 || flags ||
        shutdown(s,SD_SEND)) ExitProcess(54);
    if (WaitForSingleObject(rx.hEvent,4000)!=WAIT_OBJECT_0 ||
        !WSAGetOverlappedResult(s,&rx,&bytes,FALSE,&flags) || bytes!=5 || flags ||
        data[0]!='h' || data[2]!='l' || data[4]!='o' || closesocket(s)) ExitProcess(55);
    s=socket(AF_INET,SOCK_STREAM,0);
    if (s==INVALID_SOCKET || connect(s,(struct sockaddr *)dest,sizeof(*dest)) ||
        WSARecv(s,recv_buf,1,NULL,&flags,&rx,NULL)!=SOCKET_ERROR || WSAGetLastError()!=WSA_IO_PENDING ||
        closesocket(s) || WaitForSingleObject(rx.hEvent,4000)!=WAIT_OBJECT_0 ||
        (LONG)rx.Internal!=(LONG)0xc0000120 || rx.InternalHigh) ExitProcess(56);
    if (!WSACloseEvent(tx.hEvent) || !WSACloseEvent(rx.hEvent) || !WSACloseEvent(event)) ExitProcess(57);
}
#endif

#ifndef SO_RANDOMIZE_PORT
#define SO_RANDOMIZE_PORT 0x3005
#endif

static void check_ephemeral_ports(void)
{
    SOCKET sockets[3];
    struct sockaddr_in local[3]={0};
    for (int i=0;i<3;i++) {
        SOCKET s=sockets[i]=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
        int value=-1,size=sizeof(value);
        if (s==INVALID_SOCKET || getsockopt(s,SOL_SOCKET,SO_RANDOMIZE_PORT,(char *)&value,&size) ||
            value || size!=sizeof(value)) ExitProcess(111);
        value=1;
        if (setsockopt(s,SOL_SOCKET,SO_RANDOMIZE_PORT,(char *)&value,sizeof(value))) ExitProcess(112);
        value=0;
        if (getsockopt(s,SOL_SOCKET,SO_RANDOMIZE_PORT,(char *)&value,&size) || value!=1) ExitProcess(113);
        local[i].sin_family=AF_INET;
        if (!i) local[i].sin_port=htons(40123);
        size=sizeof(local[i]);
        if (bind(s,(struct sockaddr *)&local[i],size) ||
            getsockname(s,(struct sockaddr *)&local[i],&size) ||
            (i ? ntohs(local[i].sin_port)<49152 : ntohs(local[i].sin_port)!=40123)) ExitProcess(114);
        if (!setsockopt(s,SOL_SOCKET,SO_RANDOMIZE_PORT,(char *)&value,sizeof(value)) ||
            WSAGetLastError()!=WSAEINVAL) ExitProcess(115);
    }
    if (local[1].sin_port==local[2].sin_port) ExitProcess(116);
    for (int i=0;i<3;i++) if (closesocket(sockets[i])) ExitProcess(117);
}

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
    check_socket_catalog(2,TRUE);
#ifdef _WIN64
    check_wide_resolver();
#endif
    check_interfaces();
    check_adapters();
    check_addresses();
    if (getaddrinfo("echo.test","http",&hints,&info) || !info || !info->ai_canonname ||
        info->ai_family!=AF_INET || !info->ai_next || info->ai_next->ai_family!=AF_INET6 ||
        info->ai_next->ai_next) ExitProcess(2);
    struct hostent *host=gethostbyname("echo.test");
    if (!host || !host->h_addr_list[0] || host->h_addr_list[1] ||
        *(ULONG *)host->h_addr_list[0]!=inet_addr("192.0.2.8")) ExitProcess(3);
#ifdef _WIN64
    check_events((struct sockaddr_in *)info->ai_addr);
#endif
    check_ephemeral_ports();
    check_tcp((struct sockaddr_in *)info->ai_addr);
    check_udp((struct sockaddr_in6 *)info->ai_next->ai_addr);
    freeaddrinfo(info);
    hints.ai_flags=AI_NUMERICHOST;
    if (getaddrinfo("echo.test",NULL,&hints,&info)!=EAI_NONAME || info) ExitProcess(4);
#ifdef _WIN64
    check_resolver_cleanup();
#else
    if (WSACleanup()) ExitProcess(5);
#endif
    ExitProcess(42);
}
