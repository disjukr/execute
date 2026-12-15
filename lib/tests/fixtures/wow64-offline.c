#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <shlwapi.h>
#include <wininet.h>

void start(void)
{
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
    if (socket(AF_INET,SOCK_STREAM,0)!=INVALID_SOCKET || WSAGetLastError()!=WSAENETDOWN ||
        WSACleanup() || WSACleanup()!=SOCKET_ERROR || WSAGetLastError()!=WSANOTINITIALISED) ExitProcess(5);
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
    ExitProcess(42);
}
