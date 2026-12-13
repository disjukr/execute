/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#include <windows.h>
#include <ctxtcall.h>

static const IID callback_id={0x1da,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static DWORD owner;
static IContextCallback *context;

static HRESULT WINAPI invoke(ComCallData *data)
{
    if (GetCurrentThreadId()!=owner) return E_FAIL;
    *(DWORD *)data->pUserDefined=42;
    return S_FALSE;
}

static DWORD WINAPI worker(void *arg)
{
    DWORD result=0;
    ComCallData data={.pUserDefined=&result};
    if (FAILED(CoInitializeEx(NULL,COINIT_MULTITHREADED))) return 1;
    HRESULT hr=IContextCallback_ContextCallback(context,invoke,&data,&callback_id,0,NULL);
    CoUninitialize();
    return hr==S_FALSE ? result : 2;
}

void start(void)
{
    owner=GetCurrentThreadId();
    if (FAILED(CoInitializeEx(NULL,COINIT_APARTMENTTHREADED))) ExitProcess(3);
    if (FAILED(CoGetObjectContext(&callback_id,(void **)&context))) ExitProcess(4);
    HANDLE thread=CreateThread(NULL,0,worker,NULL,0,NULL);
    if (!thread) ExitProcess(5);
    DWORD result=0;
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg,NULL,0,0,PM_REMOVE)) DispatchMessageW(&msg);
        DWORD status=WaitForSingleObject(thread,5);
        if (status==WAIT_OBJECT_0) break;
        if (status!=WAIT_TIMEOUT) ExitProcess(6);
    }
    GetExitCodeThread(thread,&result);
    CloseHandle(thread);
    IContextCallback_Release(context);
    CoUninitialize();
    ExitProcess(result);
}
