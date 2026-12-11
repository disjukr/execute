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

static DWORD WINAPI finish_transfer(void *context)
{
    OVERLAPPED *operation=context;
    Sleep(20);
    operation->InternalHigh=4;
    InterlockedExchange((LONG *)&operation->Internal,0);
    return SetEvent(operation->hEvent) ? 0 : 1;
}

static unsigned test_file_device_queries(HMODULE module,HANDLE file)
{
    BOOL (WINAPI *cancel)(HANDLE,LPOVERLAPPED)=(void *)GetProcAddress(module,"CancelIoEx");
    BOOL (WINAPI *complete)(HANDLE,LPOVERLAPPED,LPDWORD,BOOL)=(void *)GetProcAddress(module,"GetOverlappedResult");
    BOOL (WINAPI *wait_pipe)(LPCWSTR,DWORD)=(void *)GetProcAddress(module,"WaitNamedPipeW");
    BOOL (WINAPI *peek)(HANDLE,void *,DWORD,DWORD *,DWORD *,DWORD *)=(void *)GetProcAddress(module,"PeekNamedPipe");
    if (!cancel || !complete || !wait_pipe || !peek) return 20;
    OVERLAPPED operation={.Internal=0x103,.InternalHigh=1};
    DWORD transferred=77;
    if (cancel(file,NULL) || GetLastError()!=ERROR_NOT_FOUND ||
        cancel(file,&operation) || GetLastError()!=ERROR_NOT_FOUND) return 21;
    if (peek(file,NULL,0,&transferred,NULL,NULL) || GetLastError()!=ERROR_INVALID_FUNCTION || transferred!=77 ||
        peek(INVALID_HANDLE_VALUE,NULL,0,NULL,NULL,NULL) || GetLastError()!=ERROR_INVALID_HANDLE) return 22;
    if (wait_pipe(L"\\\\.\\pIpE\\warp",INFINITE) || GetLastError()!=ERROR_FILE_NOT_FOUND ||
        wait_pipe(L"//./pipe/warp",0) || GetLastError()!=ERROR_FILE_NOT_FOUND ||
        wait_pipe(L"\\\\.\\pipe\\",0) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        wait_pipe(L"\\\\?\\pipe\\warp",0) || GetLastError()!=ERROR_BAD_PATHNAME ||
        wait_pipe(L"ordinary.file",0) || GetLastError()!=ERROR_BAD_PATHNAME) return 23;
    if (complete(file,&operation,&transferred,FALSE) || GetLastError()!=ERROR_IO_INCOMPLETE ||
        transferred!=77) return 24;
    operation.Internal=0xc0000120;
    if (complete(file,&operation,&transferred,FALSE) || GetLastError()!=ERROR_OPERATION_ABORTED ||
        transferred!=1) return 25;
    operation.Internal=0x103;
    operation.hEvent=CreateEventW(NULL,TRUE,FALSE,NULL);
    if (!operation.hEvent || cancel(operation.hEvent,&operation) || GetLastError()!=ERROR_INVALID_HANDLE) return 26;
    HANDLE thread=CreateThread(NULL,0,finish_transfer,&operation,0,NULL);
    if (!thread || !complete(file,&operation,&transferred,TRUE) || transferred!=4 || GetLastError() ||
        WaitForSingleObject(thread,5000)!=WAIT_OBJECT_0 || !CloseHandle(thread) || !CloseHandle(operation.hEvent)) return 27;
    return 0;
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
    const unsigned device_error=test_file_device_queries(kernel32,input);
    if (device_error) return device_error;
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
