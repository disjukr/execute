#include <winsock2.h>
#include <windows.h>
#include "winsock-offline.h"

/* Cross the worker/process boundary without an outbound provider. */
static void check_session_tcp(BOOL child)
{
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2,2),&wsa)) ExitProcess(101);
    SOCKET s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(6007)};
    addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    int timeout=20000;
    char byte;
    if (s==INVALID_SOCKET || setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,(char *)&timeout,sizeof(timeout))) ExitProcess(102);
    if (child) {
        if (connect(s,(struct sockaddr *)&addr,sizeof(addr))) ExitProcess(103);
        if (send(s,"A",1,0)!=1 || shutdown(s,SD_SEND)) ExitProcess(104);
        if (recv(s,&byte,1,0)!=1 || byte!='B') ExitProcess(105);
    } else {
        if (bind(s,(struct sockaddr *)&addr,sizeof(addr)) || listen(s,2)) ExitProcess(106);
        WCHAR path[MAX_PATH],cmd[]=L"@child";
        STARTUPINFOW si={.cb=sizeof(si)};
        PROCESS_INFORMATION process;
        if (!GetModuleFileNameW(NULL,path,MAX_PATH) ||
            !CreateProcessW(path,cmd,NULL,NULL,FALSE,0,NULL,NULL,&si,&process)) ExitProcess(107);
        fd_set reads;
        reads.fd_count=1;
        reads.fd_array[0]=s;
        struct timeval limit={20,0};
        if (select(0,&reads,NULL,NULL,&limit)!=1) ExitProcess(108);
        int size=sizeof(addr);
        SOCKET peer=accept(s,(struct sockaddr *)&addr,&size);
        if (peer==INVALID_SOCKET || !addr.sin_port || addr.sin_addr.s_addr!=htonl(INADDR_LOOPBACK)) ExitProcess(109);
        if (recv(peer,&byte,1,MSG_PEEK)!=1 || byte!='A' || recv(peer,&byte,1,0)!=1 || byte!='A' ||
            recv(peer,&byte,1,0)!=0) ExitProcess(110);
        if (send(peer,"B",1,0)!=1 || closesocket(peer)) ExitProcess(111);
        DWORD status;
        if (WaitForSingleObject(process.hProcess,20000)!=WAIT_OBJECT_0 ||
            !GetExitCodeProcess(process.hProcess,&status) || status!=42) ExitProcess(112);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    if (closesocket(s) || WSACleanup()) ExitProcess(113);
}

void start(void)
{
    BOOL child=GetCommandLineW()[0]=='@';
    if (!child) check_winsock();
    check_session_tcp(child);
    ExitProcess(42);
}
