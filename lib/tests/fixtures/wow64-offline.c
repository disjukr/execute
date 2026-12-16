#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <shlwapi.h>
#include <wininet.h>

static unsigned created,closing;
static void CALLBACK status_change(HINTERNET handle,DWORD_PTR context,DWORD status,void *data,DWORD size)
{
    if (!handle || !data || size!=sizeof(HINTERNET) || (context!=7 && context!=8)) ExitProcess(11);
    if (status==INTERNET_STATUS_HANDLE_CREATED) ++created;
    if (status==INTERNET_STATUS_HANDLE_CLOSING) ++closing;
}

static void check_udp(void)
{
    SOCKET socket1=socket(AF_INET,SOCK_DGRAM,0),socket2=socket(AF_INET,SOCK_DGRAM,0);
    struct sockaddr_in dest={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)},from;
    int len=sizeof(dest);
    char data[6];
    ULONG n=1;
    if (bind(socket1,(struct sockaddr *)&dest,len) || getsockname(socket1,(struct sockaddr *)&dest,&len) ||
        ioctlsocket(socket1,FIONBIO,&n) || recvfrom(socket1,data,1,0,NULL,NULL)!=SOCKET_ERROR ||
        WSAGetLastError()!=WSAEWOULDBLOCK) ExitProcess(30);
    WSABUF out[]={{2,"ab"},{0,NULL},{3,"cde"}};
    if (WSASendTo(socket2,out,3,&n,0,(struct sockaddr *)&dest,len,NULL,NULL) || n!=5 ||
        ioctlsocket(socket1,FIONREAD,&n) || n!=5) ExitProcess(31);
    fd_set reads;
    FD_ZERO(&reads);
    FD_SET(socket1,&reads);
    struct timeval poll={0};
    if (select(0,&reads,NULL,NULL,&poll)!=1 || !FD_ISSET(socket1,&reads) ||
        recvfrom(socket1,data,6,MSG_PEEK,(struct sockaddr *)&from,&len)!=5 ||
        data[0]!='a' || data[2]!='c' || data[4]!='e' || !from.sin_port ||
        from.sin_addr.s_addr!=htonl(INADDR_LOOPBACK)) ExitProcess(32);
    if (recv(socket1,data,2,0)!=SOCKET_ERROR || WSAGetLastError()!=WSAEMSGSIZE ||
        ioctlsocket(socket1,FIONREAD,&n) || n || select(0,&reads,NULL,NULL,&poll) || reads.fd_count)
        ExitProcess(33);
    if (connect(socket1,(struct sockaddr *)&from,len) || send(socket1,"",0,0) ||
        recv(socket2,data,6,0) || sendto(socket2,"OK",2,0,(struct sockaddr *)&dest,len)!=2 ||
        recv(socket1,data,6,0)!=2 || data[1]!='K') ExitProcess(34);
    dest.sin_addr.s_addr=htonl(0xc0000201);
    if (sendto(socket2,"abc",3,0,(struct sockaddr *)&dest,len)!=SOCKET_ERROR ||
        WSAGetLastError()!=WSAENETUNREACH) ExitProcess(35);
    int timeout=20;
    if (setsockopt(socket2,SOL_SOCKET,SO_RCVTIMEO,(char *)&timeout,4) ||
        recv(socket2,data,1,0)!=SOCKET_ERROR || WSAGetLastError()!=WSAETIMEDOUT ||
        closesocket(socket1) || closesocket(socket2)) ExitProcess(36);
}

static DWORD WINAPI send_later(void *arg)
{
    Sleep(20);
    return send((SOCKET)arg,"reply",5,0)==5 ? 42 : 1;
}

static void check_tcp(void)
{
    struct sockaddr_in dest={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)},from;
    int len=sizeof(dest);
    SOCKET server=socket(AF_INET,SOCK_STREAM,0),client=socket(AF_INET,SOCK_STREAM,0);
    ULONG n=1;
    if (bind(server,(struct sockaddr *)&dest,len) || getsockname(server,(struct sockaddr *)&dest,&len) ||
        listen(server,2) || ioctlsocket(server,FIONBIO,&n) || accept(server,NULL,NULL)!=INVALID_SOCKET ||
        WSAGetLastError()!=WSAEWOULDBLOCK) ExitProcess(37);
    if (ioctlsocket(client,FIONBIO,&n) ||
        connect(client,(struct sockaddr *)&dest,len)!=SOCKET_ERROR || WSAGetLastError()!=WSAEWOULDBLOCK)
        ExitProcess(38);
    fd_set reads,writes;
    FD_ZERO(&reads);
    FD_ZERO(&writes);
    FD_SET(server,&reads);
    FD_SET(client,&reads);
    FD_SET(client,&writes);
    struct timeval poll={0};
    if (select(0,&reads,&writes,NULL,&poll)!=2 || reads.fd_count!=1 || !FD_ISSET(server,&reads) ||
        !FD_ISSET(client,&writes)) ExitProcess(39);
    if (send(client,"abc",3,0)!=3 || send(client,"de",2,0)!=2) ExitProcess(40);
    SOCKET child=accept(server,(struct sockaddr *)&from,&len);
    char a[2],b[6];
    if (child==INVALID_SOCKET || closesocket(server) || getpeername(child,(struct sockaddr *)&dest,&len) ||
        dest.sin_port!=from.sin_port || recv(child,a,2,MSG_PEEK)!=2 || a[0]!='a') ExitProcess(41);
    WSABUF buffers[]={{2,a},{2,b}};
    DWORD flags=0;
    if (WSARecv(child,buffers,2,&n,&flags,NULL,NULL) || flags || n!=4 || a[0]!='a' || a[1]!='b' ||
        b[0]!='c' || b[1]!='d' || ioctlsocket(child,FIONREAD,&n) || n!=1) ExitProcess(43);
    if (shutdown(client,SD_SEND) || recv(child,b,6,0)!=1 || b[0]!='e' ||
        recv(child,b,6,0) || send(client,"X",1,0)!=SOCKET_ERROR || WSAGetLastError()!=WSAESHUTDOWN)
        ExitProcess(44);
    HANDLE worker=CreateThread(NULL,0,send_later,(void *)child,0,NULL);
    FD_ZERO(&reads);
    FD_SET(client,&reads);
    struct timeval timeout={10,0};
    if (!worker || select(0,&reads,NULL,NULL,&timeout)!=1 || !FD_ISSET(client,&reads) ||
        recv(client,b,6,0)!=5 || b[0]!='r' || b[4]!='y' ||
        WaitForSingleObject(worker,10000)!=WAIT_OBJECT_0 || !CloseHandle(worker)) ExitProcess(45);
    if (closesocket(child) || recv(client,b,6,0) || closesocket(client)) ExitProcess(46);
}

static void check_connect_errors(void)
{
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    SOCKET server=socket(AF_INET,SOCK_STREAM,0),client=socket(AF_INET,SOCK_STREAM,0);
    int size=sizeof(addr),error;
    ULONG nonblocking=1;
    if (bind(server,(struct sockaddr *)&addr,size) || getsockname(server,(struct sockaddr *)&addr,&size) ||
        ioctlsocket(client,FIONBIO,&nonblocking) ||
        connect(client,(struct sockaddr *)&addr,size)!=SOCKET_ERROR || WSAGetLastError()!=WSAEWOULDBLOCK)
        ExitProcess(50);
    fd_set except;
    FD_ZERO(&except);
    FD_SET(client,&except);
    struct timeval poll={0};
    size=sizeof(error);
    if (select(0,NULL,NULL,&except,&poll)!=1 ||
        getsockopt(client,SOL_SOCKET,SO_ERROR,(char *)&error,&size) || error!=WSAECONNREFUSED ||
        select(0,NULL,NULL,&except,&poll) || except.fd_count) ExitProcess(51);
    if (listen(server,1) || connect(client,(struct sockaddr *)&addr,sizeof(addr))!=SOCKET_ERROR ||
        WSAGetLastError()!=WSAEWOULDBLOCK || closesocket(server)) ExitProcess(52);
    char byte;
    if (recv(client,&byte,1,0)!=SOCKET_ERROR || WSAGetLastError()!=WSAECONNRESET ||
        closesocket(client)) ExitProcess(53);
}

static void check_unreachable_retries(void)
{
    struct sockaddr_in dest={.sin_family=AF_INET,.sin_addr.s_addr=htonl(0xc0000202),.sin_port=htons(1234)};
    /* Reopening the socket must not start a fresh burst on every failure.
     * Allow coarse guest clocks and do not require an upper wall time. */
    DWORD start=GetTickCount();
    for (unsigned i=0;i<16;i++) {
        SOCKET client=socket(AF_INET,SOCK_STREAM,0);
        if (client==INVALID_SOCKET || connect(client,(struct sockaddr *)&dest,sizeof(dest))!=SOCKET_ERROR ||
            WSAGetLastError()!=WSAENETUNREACH || closesocket(client)) ExitProcess(54);
    }
    if (GetTickCount()-start<4*USER_TIMER_MINIMUM) ExitProcess(55);

    ULONG nonblocking=1;
    SOCKET stream=socket(AF_INET,SOCK_STREAM,0),udp=socket(AF_INET,SOCK_DGRAM,0);
    if (ioctlsocket(stream,FIONBIO,&nonblocking) ||
        connect(stream,(struct sockaddr *)&dest,sizeof(dest))!=SOCKET_ERROR ||
        WSAGetLastError()!=WSAENETUNREACH || closesocket(stream)) ExitProcess(56);
    if (connect(udp,(struct sockaddr *)&dest,sizeof(dest))!=SOCKET_ERROR ||
        WSAGetLastError()!=WSAENETUNREACH || closesocket(udp)) ExitProcess(57);
}

static void check_sockets(void)
{
    struct sockaddr_in address={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)},actual;
    if (socket(AF_INET6,SOCK_STREAM,0)!=INVALID_SOCKET || WSAGetLastError()!=WSAEAFNOSUPPORT ||
        socket(AF_INET,SOCK_DGRAM,IPPROTO_TCP)!=INVALID_SOCKET || WSAGetLastError()!=WSAEPROTONOSUPPORT)
        ExitProcess(22);
    SOCKET a=socket(AF_INET,SOCK_STREAM,0),b=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if (a==INVALID_SOCKET || b==INVALID_SOCKET || a==b) ExitProcess(23);
    ULONG nonblocking=1;
    int size=sizeof(address),value=1,n=sizeof(value);
    if (ioctlsocket(a,FIONBIO,&nonblocking) ||
        setsockopt(a,IPPROTO_TCP,TCP_NODELAY,(const char *)&value,sizeof(value)) ||
        getsockname(a,(struct sockaddr *)&actual,&size)!=SOCKET_ERROR || WSAGetLastError()!=WSAEINVAL ||
        bind(a,(const struct sockaddr *)&address,-1)!=SOCKET_ERROR || WSAGetLastError()!=WSAEFAULT ||
        bind(a,(const struct sockaddr *)&address,sizeof(address)) ||
        getsockname(a,(struct sockaddr *)&actual,&size) || size!=sizeof(actual) ||
        actual.sin_addr.s_addr!=address.sin_addr.s_addr || !actual.sin_port) ExitProcess(24);
    value=0;
    if (getsockopt(a,IPPROTO_TCP,TCP_NODELAY,(char *)&value,&n) || !value || n!=4 ||
        bind(b,(const struct sockaddr *)&actual,sizeof(actual))!=SOCKET_ERROR ||
        WSAGetLastError()!=WSAEADDRINUSE || listen(a,2)) ExitProcess(25);
    value=0;
    if (setsockopt(b,SOL_SOCKET,SO_DONTLINGER,(const char *)&value,4)) ExitProcess(47);
    struct linger linger;
    if (getsockopt(b,SOL_SOCKET,SO_LINGER,(char *)&linger,&n) || !linger.l_onoff || linger.l_linger)
        ExitProcess(48);
    value=1;
    if (setsockopt(b,SOL_SOCKET,SO_DONTLINGER,(const char *)&value,4) ||
        getsockopt(b,SOL_SOCKET,SO_LINGER,(char *)&linger,&n) || linger.l_onoff) ExitProcess(49);
    /* A local socket is usable with no network adapter. A TEST-NET address
     * still has no route and cannot cause a host connection. */
    address.sin_addr.s_addr=htonl(0xc0000201);
    address.sin_port=htons(1234);
    if (connect(b,(const struct sockaddr *)&address,sizeof(address))!=SOCKET_ERROR ||
        WSAGetLastError()!=WSAENETUNREACH) ExitProcess(26);
    if (closesocket(a) || closesocket(a)!=SOCKET_ERROR || WSAGetLastError()!=WSAENOTSOCK ||
        bind(b,(const struct sockaddr *)&actual,sizeof(actual))) ExitProcess(27);
    /* Last cleanup releases b. A fresh startup cannot recover it. */
    WSADATA data;
    if (WSACleanup() || WSAStartup(0x202,&data) ||
        closesocket(b)!=SOCKET_ERROR || WSAGetLastError()!=WSAENOTSOCK) ExitProcess(28);
}

void start(void)
{
    if (socket(AF_INET,SOCK_STREAM,0)!=INVALID_SOCKET || WSAGetLastError()!=WSANOTINITIALISED)
        ExitProcess(21);
    ULONG size=42;
    if (GetAdaptersInfo(NULL,NULL)!=ERROR_INVALID_PARAMETER ||
        GetAdaptersInfo(NULL,&size)!=ERROR_NO_DATA || size!=42) ExitProcess(1);
    struct { WSADATA data; DWORD end; } state;
    state.end=42;
    state.data.lpVendorInfo=(void *)0xbeef;
    if (WSAStartup(0,&state.data)!=WSAVERNOTSUPPORTED || WSAStartup(0x202,NULL)!=WSAEFAULT ||
        WSAStartup(0x301,&state.data) || state.data.wVersion!=0x101 ||
        state.data.lpVendorInfo!=(void *)0xbeef || state.end!=42) ExitProcess(2);
    if (WSAStartup(0x202,&state.data) || state.data.wVersion!=0x202 || WSACleanup()) ExitProcess(3);
    if (htons(0x1234)!=0x3412 || ntohl(0x56781234)!=0x34127856) ExitProcess(4);
    if (inet_addr("127.0.0.1")!=htonl(INADDR_LOOPBACK) || inet_addr("0177.1")!=htonl(INADDR_LOOPBACK) ||
        inet_addr("0x7f.0.0.1")!=htonl(INADDR_LOOPBACK) || inet_addr("10.0.0.256")!=INADDR_NONE)
        ExitProcess(29);
    check_sockets();
    check_udp();
    check_tcp();
    check_unreachable_retries();
    check_connect_errors();
    if (WSACleanup() || WSACleanup()!=SOCKET_ERROR || WSAGetLastError()!=WSANOTINITIALISED) ExitProcess(5);
    const WCHAR *path=L"C:\\Test\\game.exe";
    if (PathFindExtensionW(path)!=path+12) ExitProcess(6);
    if (PathFindFileNameW(path)!=path+8) ExitProcess(8);
    if (GetThreadPriority(GetCurrentThread())==THREAD_PRIORITY_ERROR_RETURN) ExitProcess(7);
    if (!GetPriorityClass(GetCurrentProcess())) ExitProcess(9);
    DWORD status=0;
    if (InternetGetConnectedState(&status,0) || status!=INTERNET_CONNECTION_OFFLINE ||
        InternetAttemptConnect(0)!=ERROR_NOT_CONNECTED ||
        InternetCheckConnectionA("https://example.invalid/",FLAG_ICC_FORCE_CONNECTION,0) ||
        GetLastError()!=ERROR_NOT_CONNECTED) ExitProcess(10);
    HINTERNET session=InternetOpenA("test",INTERNET_OPEN_TYPE_DIRECT,NULL,NULL,0);
    DWORD timeout=3200;
    if (!session || InternetSetStatusCallback(session,status_change) ||
        !InternetSetOptionA(session,INTERNET_OPTION_CONNECT_TIMEOUT,&timeout,sizeof(timeout))) ExitProcess(12);
    HINTERNET host=InternetConnectA(session,"example.invalid",80,NULL,NULL,INTERNET_SERVICE_HTTP,0,7);
    HINTERNET req=HttpOpenRequestW(host,L"GET",L"/",NULL,NULL,NULL,0,8);
    DWORD value=0,bytes=sizeof(value);
    if (!host || !req || created!=2 ||
        !InternetQueryOptionA(req,INTERNET_OPTION_HANDLE_TYPE,&value,&bytes) || value!=INTERNET_HANDLE_TYPE_HTTP_REQUEST ||
        !InternetQueryOptionW(req,INTERNET_OPTION_CONNECT_TIMEOUT,&value,&bytes) || value!=timeout ||
        !InternetQueryOptionA(req,INTERNET_OPTION_CONTEXT_VALUE,&value,&bytes) || value!=8) ExitProcess(13);
    if (HttpSendRequestA(req,NULL,0,NULL,0) || GetLastError()!=ERROR_INTERNET_DISCONNECTED ||
        InternetReadFile(req,&value,sizeof(value),&bytes) || bytes ||
        GetLastError()!=ERROR_INTERNET_INCORRECT_HANDLE_STATE) ExitProcess(14);
    if (!InternetCloseHandle(session) || closing!=2 || InternetCloseHandle(host) ||
        GetLastError()!=ERROR_INVALID_HANDLE || InternetCloseHandle(req)) ExitProcess(15);
    if (!FreeConsole() || !AllocConsole() || AllocConsole() ||
        GetLastError()!=ERROR_ACCESS_DENIED) ExitProcess(16);
    HANDLE output=GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode;
    WCHAR title[8];
    if (!output || !SetConsoleMode(output,ENABLE_PROCESSED_OUTPUT) ||
        !GetConsoleMode(output,&mode) || mode!=ENABLE_PROCESSED_OUTPUT ||
        !SetConsoleTitleW(L"guest") || GetConsoleTitleW(title,8)!=5 ||
        title[0]!='g' || title[4]!='t' || title[5]) ExitProcess(17);
    DWORD written=0;
    if (!WriteConsoleA(output,"abc",3,&written,NULL) || written!=3 ||
        !WriteConsoleW(output,L"\x03b1\n",2,&written,NULL) || written!=2) ExitProcess(19);
    if (!FreeConsole() || GetConsoleMode(output,&mode) || !FreeConsole()) ExitProcess(18);
    if (WriteConsoleA(NULL,"x",1,&written,NULL) || written || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(20);
    TerminateProcess(GetCurrentProcess(),42);
    ExitProcess(21);
}
