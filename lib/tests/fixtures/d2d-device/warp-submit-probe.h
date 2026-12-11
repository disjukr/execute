/* SPDX-License-Identifier: MIT */
static void check_warp_submit(HMODULE win32u,UINT context)
{
    const LONG unsupported=(LONG)0xc00000bb, invalid=(LONG)0xc000000d;
    const LONG access_violation=(LONG)0xc0000005, invalid_handle=(LONG)0xc0000008;
    kmt_operation submit=require(win32u,"NtGdiDdDDISubmitCommand");
    HMODULE kernel=LoadLibraryW(L"kernel32.dll");
    if (!kernel) ExitProcess(130);
#define GET_KERNEL(name) __typeof__(&name) p##name=(void *)GetProcAddress(kernel,#name)
    GET_KERNEL(CreateEventW);
    GET_KERNEL(WaitForSingleObject);
    GET_KERNEL(SetEvent);
    GET_KERNEL(CloseHandle);
    GET_KERNEL(VirtualAlloc);
    GET_KERNEL(VirtualFree);
#undef GET_KERNEL
    if (!pCreateEventW || !pWaitForSingleObject || !pSetEvent || !pCloseHandle || !pVirtualAlloc || !pVirtualFree)
        ExitProcess(130);
    HANDLE event=pCreateEventW(NULL,TRUE,FALSE,NULL);
    HANDLE auto_event=pCreateEventW(NULL,FALSE,FALSE,NULL);
    BYTE *commands=pVirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if (!event || !auto_event || !commands) ExitProcess(131);

    static struct { UINT64 reserved[35]; UINT tag,size; HANDLE wait,event; }
        sync={.tag=0x434e5953,.size=0x18};
    static struct {
        BYTE *commands;
        UINT length,flags;
        UINT64 token;
        UINT count,contexts[64];
        void *private_data;
        UINT private_size,primaries,written[16],history_count;
        UINT *history;
    } request={.length=4096,.count=1,.private_data=&sync,.private_size=sizeof(sync)};
    request.commands=commands;
    request.contexts[0]=context;
    sync.event=event;

    if (submit(&request) || pWaitForSingleObject(event,0)!=WAIT_TIMEOUT) ExitProcess(132);
    commands[4095]=1;
    if (submit(&request)!=unsupported || pWaitForSingleObject(event,0)!=WAIT_TIMEOUT) ExitProcess(133);
    commands[4095]=0;
    sync.wait=event;
    if (submit(&request)!=unsupported) ExitProcess(134);
    sync.wait=NULL;
    sync.event=auto_event;
    if (submit(&request)!=unsupported || pWaitForSingleObject(auto_event,0)!=WAIT_TIMEOUT) ExitProcess(135);
    sync.event=(HANDLE)(UINT_PTR)1;
    if (submit(&request)!=invalid_handle) ExitProcess(136);
    sync.event=event;
    request.contexts[0]=0;
    if (submit(&request)!=invalid_handle) ExitProcess(137);
    request.contexts[0]=context;
    request.count=0;
    if (submit(&request)!=invalid) ExitProcess(138);
    request.count=1;
    request.commands=(void *)4096;
    if (submit(&request)!=access_violation) ExitProcess(139);
    request.commands=commands;
    if (submit(&request) || !pSetEvent(event) || pWaitForSingleObject(event,0)!=WAIT_OBJECT_0)
        ExitProcess(140);
    if (!pVirtualFree(commands,0,MEM_RELEASE) || !pCloseHandle(auto_event) || !pCloseHandle(event))
        ExitProcess(141);
}
