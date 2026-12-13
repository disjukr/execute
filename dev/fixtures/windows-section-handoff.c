/* SPDX-License-Identifier: MIT
 * A launcher passes a prepared section and a completion event to its child.
 * No handle inheritance or host Windows process handles are involved. */
#include <windows.h>

static void child(const WCHAR *args)
{
    DWORD fields[3]={0};
    for (UINT j=0;j<3;j++)
        for (UINT i=0;i<8;i++) {
            WCHAR c=*args++;
            fields[j]=(fields[j]<<4)|(c>='a'?c-'a'+10:c-'0');
        }
    HANDLE process=OpenProcess(PROCESS_QUERY_INFORMATION,FALSE,fields[0]);
    HANDLE section=NULL,event=NULL;
    if (!process || DuplicateHandle(process,(HANDLE)(UINT_PTR)fields[1],GetCurrentProcess(),
        &section,0,FALSE,DUPLICATE_SAME_ACCESS) || GetLastError()!=ERROR_ACCESS_DENIED) ExitProcess(11);
    CloseHandle(process);
    process=OpenProcess(PROCESS_DUP_HANDLE,FALSE,fields[0]);
    if (!process || !DuplicateHandle(process,(HANDLE)(UINT_PTR)fields[1],GetCurrentProcess(),
        &section,0,FALSE,DUPLICATE_SAME_ACCESS)) ExitProcess(12);
    if (!DuplicateHandle(process,(HANDLE)(UINT_PTR)fields[2],GetCurrentProcess(),
        &event,0,FALSE,DUPLICATE_SAME_ACCESS)) ExitProcess(13);
    CloseHandle(process);
    DWORD *view=MapViewOfFile(section,FILE_MAP_READ,0,0,16);
    if (!view || view[0]!=0x1234abcd || !SetEvent(event)) ExitProcess(14);
    CloseHandle(section);
    CloseHandle(event);
    if (view[0]!=0x1234abcd || !UnmapViewOfFile(view)) ExitProcess(15);
    ExitProcess(42);
}
void start(void)
{
    WCHAR *args=GetCommandLineW();
    if (args[0]=='!') child(args+1);
    HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,16,NULL);
    HANDLE event=CreateEventW(NULL,FALSE,FALSE,NULL);
    DWORD *view=MapViewOfFile(section,FILE_MAP_WRITE,0,0,16);
    if (!view || !event) ExitProcess(21);
    view[0]=0x1234abcd;
    WCHAR path[MAX_PATH],line[26];
    DWORD fields[]={GetCurrentProcessId(),(DWORD)(UINT_PTR)section,(DWORD)(UINT_PTR)event};
    line[0]='!';line[25]=0;
    for (UINT j=0;j<3;j++) for (UINT i=0;i<8;i++)
        line[1+8*j+i]=L"0123456789abcdef"[(fields[j]>>(28-4*i))&15];
    STARTUPINFOW startup={sizeof(startup)};
    PROCESS_INFORMATION pi;
    if (!GetModuleFileNameW(NULL,path,MAX_PATH) ||
        !CreateProcessW(path,line,NULL,NULL,FALSE,0,NULL,NULL,&startup,&pi)) ExitProcess(22);
    DWORD code=0;
    if (WaitForSingleObject(pi.hProcess,30000)!=WAIT_OBJECT_0 || !GetExitCodeProcess(pi.hProcess,&code)) ExitProcess(23);
    if (code!=42) ExitProcess(code?code:24);
    if (WaitForSingleObject(event,0)!=WAIT_OBJECT_0) ExitProcess(25);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    UnmapViewOfFile(view);
    CloseHandle(section);
    CloseHandle(event);
    ExitProcess(42);
}
