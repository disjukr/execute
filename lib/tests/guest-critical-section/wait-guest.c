/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "winternl.h"
#include "winbase.h"
#include "winerror.h"

static volatile DWORD called;

static DWORD WINAPI worker(void *argument)
{
    if (GetCurrentThreadId() == (DWORD)(ULONG_PTR)argument) return 99;
    called=1;
    return 81;
}

unsigned start(void)
{
    const char *name="WaitForSingleObject";
    HMODULE kernel32=GetModuleHandleW(L"kernel32.dll");
    if (!kernel32 || GetProcAddress(kernel32,name)!=(FARPROC)WaitForSingleObject) return 1;
#ifndef EXECUTE_TEST_PLAIN_KERNEL32
    HMODULE kernelbase=GetModuleHandleW(L"kernelbase.dll");
    if (!kernelbase || GetProcAddress(kernelbase,name)!=(FARPROC)WaitForSingleObject ||
        GetProcAddress(kernelbase,(const char *)79)!=(FARPROC)WaitForSingleObject) return 2;
#endif
    if (GetCommandLineW()[0]!=L'W') return 42;
    SetLastError(0x3330);
    if (WaitForSingleObject(NULL,0)!=WAIT_FAILED || GetLastError()!=ERROR_INVALID_HANDLE) return 3;
    const DWORD parent=GetCurrentThreadId();
    DWORD tid=0;
    HANDLE waiter=CreateThread(NULL,0,worker,(void *)(ULONG_PTR)parent,CREATE_SUSPENDED,&tid);
    if (!waiter || !tid || tid==parent || called) return 4;
    SetLastError(0x3331);
    if (WaitForSingleObject(waiter,0)!=WAIT_TIMEOUT || GetLastError()!=0x3331 || called) return 5;
    if (WaitForSingleObject(waiter,10)!=WAIT_TIMEOUT || GetLastError()!=0x3331 || called) return 6;
    if (ResumeThread(waiter)!=1) return 7;
    SetLastError(0x3332);
    if (WaitForSingleObject(waiter,5000)!=WAIT_OBJECT_0 || GetLastError()!=0x3332 || called!=1) return 8;
    DWORD code;
    if (!GetExitCodeThread(waiter,&code) || code!=81) return 9;
    SetLastError(0x3333);
    if (WaitForSingleObject(waiter,INFINITE)!=WAIT_OBJECT_0 || GetLastError()!=0x3333) return 10;
    if (!CloseHandle(waiter)) return 11;
    SetLastError(0x3334);
    if (WaitForSingleObject(waiter,0)!=WAIT_FAILED || GetLastError()!=ERROR_INVALID_HANDLE) return 12;
    return 42;
}
