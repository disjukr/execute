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

#include "winsock-offline.h"

void start(void)
{
    ULONG size=42;
    if (GetAdaptersInfo(NULL,NULL)!=ERROR_INVALID_PARAMETER ||
        GetAdaptersInfo(NULL,&size)!=ERROR_NO_DATA || size!=42) ExitProcess(1);
    if (GetInterfaceInfo(NULL,NULL)!=ERROR_INVALID_PARAMETER ||
        GetInterfaceInfo(NULL,&size)!=ERROR_NO_DATA || size!=42) ExitProcess(32);
    if (GetAdaptersAddresses(AF_UNSPEC,0,NULL,NULL,NULL)!=ERROR_INVALID_PARAMETER ||
        GetAdaptersAddresses(AF_UNSPEC,0,NULL,NULL,&size)!=ERROR_NO_DATA ||
        GetAdaptersAddresses(AF_INET,0,NULL,NULL,&size)!=ERROR_NO_DATA || size!=42) ExitProcess(31);
    FIXED_INFO info;
    if (GetNetworkParams(NULL,&size)!=ERROR_BUFFER_OVERFLOW || size!=sizeof(info) ||
        GetNetworkParams(&info,&size) || info.CurrentDnsServer!=&info.DnsServerList ||
        info.DnsServerList.Next || info.DnsServerList.IpAddress.String[0] ||
        info.EnableRouting || !info.HostName[0]) ExitProcess(30);
    check_winsock();
    const WCHAR *path=L"C:\\Test\\game.exe";
    if (PathFindExtensionW(path)!=path+12) ExitProcess(6);
    if (PathFindFileNameW(path)!=path+8) ExitProcess(8);
    if (!PathMatchSpecW(L"자료.HWP",L"*.txt;  ??.hwp") ||
        PathMatchSpecW(L"자료.HWP",L"?.hwp") ||
        PathMatchSpecExW(L"readme",L"*.*",0)!=S_OK ||
        PathMatchSpecExW(L"readme",L"*.log",0)!=S_FALSE ||
        !PathMatchSpecA("report.TXT","*.doc;*.txt") ||
        PathMatchSpecExA("demo","*.bin",0)!=S_FALSE) ExitProcess(101);
    UINT previous_mode=SetErrorMode(SEM_NOGPFAULTERRORBOX);
    if (!PathFileExistsA("D:\\Programs\\Family\\wow64-offline.exe") ||
        !PathFileExistsW(L"D:\\Programs\\Family\\wow64-offline.exe") ||
        PathFileExistsA("D:\\Programs\\Family\\missing.txt") || PathFileExistsA(NULL) ||
        SetErrorMode(previous_mode)!=SEM_NOGPFAULTERRORBOX) ExitProcess(102);
    WCHAR url[MAX_PATH],file[MAX_PATH];
    DWORD length=MAX_PATH;
    if (PathIsURLW(path) || UrlCreateFromPathW(path,url,&length,0)!=S_OK ||
        !UrlIsW(url,URLIS_FILEURL) || !PathIsURLW(url)) ExitProcess(22);
    length=MAX_PATH;
    if (PathCreateFromUrlW(url,file,&length,0)!=S_OK || StrCmpW(file,path) ||
        StrChrW(file,L':')!=file+1 || !PathRemoveFileSpecW(file) ||
        StrCmpW(file,L"C:\\Test") || PathAddBackslashW(file)!=file+8) ExitProcess(23);
    if (!PathAppendW(file,L"game.exe") || StrCmpW(file,path) || !PathIsPrefixW(L"C:\\Test",file) ||
        PathGetDriveNumberW(file)!=2 || PathSkipRootW(file)!=file+3 ||
        !PathIsSameRootW(file,L"C:\\Users") || !PathStripToRootW(file) || !PathIsRootW(file) ||
        StrCmpW(file,L"C:\\")) ExitProcess(24);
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
        !GetConsoleDisplayMode(&mode) || mode ||
        !SetConsoleTitleW(L"guest") || GetConsoleTitleW(title,8)!=5 ||
        title[0]!='g' || title[4]!='t' || title[5]) ExitProcess(17);
    DWORD written=0;
    if (!WriteConsoleA(output,"abc",3,&written,NULL) || written!=3 ||
        !WriteConsoleW(output,L"\x03b1\n",2,&written,NULL) || written!=2) ExitProcess(19);
    if (!FreeConsole() || GetConsoleMode(output,&mode) || !FreeConsole()) ExitProcess(18);
    mode=~0u;
    if (GetConsoleDisplayMode(&mode) || GetLastError()!=ERROR_INVALID_HANDLE || mode!=~0u) ExitProcess(22);
    if (WriteConsoleA(NULL,"x",1,&written,NULL) || written || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(20);
    TerminateProcess(GetCurrentProcess(),42);
    ExitProcess(21);
}
