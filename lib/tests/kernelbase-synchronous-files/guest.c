/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "winternl.h"
#include "winbase.h"
#include "winerror.h"

static const WCHAR seed[]=L"C:\\Fixture\\seed.bin";
static const WCHAR generated[]=L"C:\\Fixture\\generated.bin";
static const WCHAR missing[]=L"C:\\Fixture\\missing.bin";

static BOOL same(const BYTE *a,const BYTE *b,unsigned size)
{
    for (unsigned i=0;i<size;++i) if (a[i]!=b[i]) return FALSE;
    return TRUE;
}

unsigned start(void)
{
    HMODULE kernel32=GetModuleHandleW(L"kernel32.dll");
    if (!kernel32 || GetProcAddress(kernel32,"ReadFile")!=(FARPROC)ReadFile ||
        GetProcAddress(kernel32,"WriteFile")!=(FARPROC)WriteFile ||
        GetProcAddress(kernel32,"CreateFileW")!=(FARPROC)CreateFileW) return 1;
#ifndef EXECUTE_TEST_PLAIN_KERNEL32
    HMODULE kernelbase=GetModuleHandleW(L"kernelbase.dll");
    if (!kernelbase || GetProcAddress(kernelbase,"ReadFile")!=(FARPROC)ReadFile ||
        GetProcAddress(kernelbase,"WriteFile")!=(FARPROC)WriteFile ||
        GetProcAddress(kernelbase,"CreateFileW")!=(FARPROC)CreateFileW ||
        GetProcAddress(kernelbase,(const char *)82)!=(FARPROC)ReadFile ||
        GetProcAddress(kernelbase,(const char *)83)!=(FARPROC)WriteFile ||
        GetProcAddress(kernelbase,(const char *)84)!=(FARPROC)CreateFileW) return 2;
#endif
    WCHAR mode=GetCommandLineW()[0];
    if (mode==L'N') return 42;
    const BYTE source[]={0x11,0x22,0x33,0x44};
    const BYTE payload[]={0x59,0x4d,0xda,0x25,0x05};
    BYTE buffer[sizeof(payload)];
    DWORD count=0;
    SetLastError(0x2001);
    if (CreateFileW(missing,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL)!=INVALID_HANDLE_VALUE ||
        GetLastError()!=ERROR_FILE_NOT_FOUND) return 3;
    HANDLE input=CreateFileW(seed,GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL);
    if (input==INVALID_HANDLE_VALUE) return 4;
    if (CreateFileW(seed,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL)!=INVALID_HANDLE_VALUE ||
        GetLastError()!=ERROR_SHARING_VIOLATION) return 5;
    SetLastError(0x2002);
    if (!ReadFile(input,buffer,2,&count,NULL) || count!=2 ||
        !same(buffer,source,2) || GetLastError()!=0x2002) return 6;
    if (!ReadFile(input,buffer,sizeof(buffer),&count,NULL) || count!=2 ||
        !same(buffer,source+2,2) || GetLastError()!=0x2002) return 7;
    buffer[0]=0x9c;
    if (!ReadFile(input,buffer,1,&count,NULL) || count!=0 ||
        buffer[0]!=0x9c || GetLastError()!=0x2002) return 8;
    if (WriteFile(input,payload,sizeof(payload),&count,NULL) || count ||
        GetLastError()!=ERROR_ACCESS_DENIED) return 9;
    if (!CloseHandle(input)) return 10;
    if (ReadFile(input,buffer,sizeof(buffer),&count,NULL) || count ||
        GetLastError()!=ERROR_INVALID_HANDLE) return 11;

    if (mode==L'R') {
        if (CreateFileW(generated,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL)!=INVALID_HANDLE_VALUE ||
            GetLastError()!=ERROR_ACCESS_DENIED) return 12;
        return 42;
    }
    if (mode!=L'W') return 13;
    SetLastError(0x2003);
    HANDLE output=CreateFileW(generated,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    if (output==INVALID_HANDLE_VALUE || GetLastError()!=ERROR_SUCCESS) return 14;
    const OVERLAPPED unused={0};
    count=111;
    if (WriteFile(output,payload,1,&count,(OVERLAPPED *)&unused) || count!=111 ||
        GetLastError()!=ERROR_INVALID_PARAMETER) return 15;
    SetLastError(0x2004);
    if (!WriteFile(output,payload,2,&count,NULL) || count!=2 || GetLastError()!=0x2004 ||
        !WriteFile(output,payload+2,3,&count,NULL) || count!=3 || GetLastError()!=0x2004) return 16;
    if (!CloseHandle(output)) return 17;
    input=CreateFileW(generated,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (input==INVALID_HANDLE_VALUE) return 18;
    if (!ReadFile(input,buffer,sizeof(buffer),&count,NULL) || count!=sizeof(payload) ||
        !same(buffer,payload,sizeof(payload)) || !CloseHandle(input)) return 19;
    return 42;
}
