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
