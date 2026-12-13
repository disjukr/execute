/* SPDX-License-Identifier: MIT */
#include <windows.h>

void start(void)
{
    HMODULE u=LoadLibraryW(L"win32u.dll"),user=GetModuleHandleW(L"user32.dll");
    BOOL (WINAPI *attach)(HWND,UINT,HANDLE *)=(void *)GetProcAddress(user,"CreateDCompositionHwndTarget");
    BOOL (WINAPI *detach)(HWND,UINT)=(void *)GetProcAddress(user,"DestroyDCompositionHwndTarget");
    LONG (WINAPI *create)(UINT *,UINT *,UINT **)=(void *)GetProcAddress(u,"NtDCompositionCreateChannel");
    LONG (WINAPI *destroy)(UINT)=(void *)GetProcAddress(u,"NtDCompositionDestroyChannel");
    LONG (WINAPI *batch)(UINT,UINT,UINT *,BYTE *)=(void *)GetProcAddress(u,"NtDCompositionProcessChannelBatchBuffer");
    LONG (WINAPI *commit)(UINT,UINT *,BYTE *,UINT,UINT)=(void *)GetProcAddress(u,"NtDCompositionCommitChannel");
    if (!attach || !detach || !create || !destroy || !batch || !commit) ExitProcess(1);
    WNDCLASSW cls={.lpfnWndProc=DefWindowProcW,.hInstance=GetModuleHandleW(NULL),.lpszClassName=L"Composition test"};
    if (!RegisterClassW(&cls)) ExitProcess(2);
    HWND hwnd=CreateWindowExW(0,cls.lpszClassName,L"Composition test",WS_VISIBLE|WS_POPUP,
        40,40,160,120,NULL,NULL,cls.hInstance,NULL);
    HANDLE target=NULL;
    UINT channel=0,size=4096,*buffer=NULL,count=0;
    BYTE retry=0;
    if (!hwnd || !attach(hwnd,1,&target) || create(&channel,&size,&buffer)) ExitProcess(3);
    /* The local offset (4, 2) and matrix translation (12, 6) must add up. */
    static const UINT commands[]={
        3,1,0,0,0xb4,0,
        2,2,0xa4,0,
        2,3,0x16,0,
        2,4,0x1e,0,
        15,4,9,64,0x3f800000,0,0,0, 0,0x3f800000,0,0, 0,0,0x3f800000,0,
            0x41400000,0x40c00000,0,0x3f800000,
        16,2,4,4,
        15,3,0,16,0x3f800000,0,0x3f800000,0x3f800000,
        15,2,0x1d,8,0x42800000,0x42000000,
        15,2,0x1c,12,0x40800000,0x40000000,0,
        16,2,0x34,3,
        16,1,0x34,2,
        5,0,0,0,
    };
    for (unsigned i=0;i<ARRAYSIZE(commands);i++) buffer[i]=commands[i];
    buffer[2]=(UINT)(UINT_PTR)target;
    if (batch(channel,sizeof(commands),&count,&retry) || count!=12 || !CloseHandle(target) ||
        commit(channel,&count,&retry,0,0)) ExitProcess(4);
    Sleep(4000);
    if (destroy(channel) || !detach(hwnd,1) || !DestroyWindow(hwnd)) ExitProcess(5);
    ExitProcess(42);
}
