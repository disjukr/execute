/* SPDX-License-Identifier: MIT */
#include <windows.h>

void start(void)
{
    BYTE *p=VirtualAlloc(NULL,8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if (!p) ExitProcess(1);
    p[4093]='A';
    p[4095]='B';
    if (lstrlenW((LPCWSTR)(p+4093))!=2 || lstrlenA((LPCSTR)(p+4093))!=1) ExitProcess(2);
    DWORD old;
    if (!VirtualProtect(p+4096,4096,PAGE_NOACCESS,&old)) ExitProcess(3);
    if (lstrlenW((LPCWSTR)(p+4093))!=0 || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(4);
    SetLastError(0);
    if (lstrlenA((LPCSTR)(p+4095))!=0 || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(5);
    p[4095]=0;
    if (lstrlenA((LPCSTR)(p+4093))!=1 || lstrlenW(L"메모장")!=3) ExitProcess(6);
    ExitProcess(42);
}
