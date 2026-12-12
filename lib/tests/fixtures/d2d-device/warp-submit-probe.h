/* SPDX-License-Identifier: MIT */
static void check_warp_submit(HMODULE win32u,UINT context)
{
    const LONG unsupported=(LONG)0xc00000bb, invalid=(LONG)0xc000000d;
    const LONG access_violation=(LONG)0xc0000005, invalid_handle=(LONG)0xc0000008;
    kmt_operation submit=require(win32u,"NtGdiDdDDISubmitCommand");
    kmt_operation signal=require(win32u,"NtGdiDdDDISignalSynchronizationObjectFromGpu2");
    HMODULE kernel=LoadLibraryW(L"kernel32.dll");
    if (!kernel) ExitProcess(130);
#define GET_KERNEL(name) __typeof__(&name) p##name=(void *)GetProcAddress(kernel,#name)
    GET_KERNEL(CreateEventW);
    GET_KERNEL(WaitForSingleObject);
    GET_KERNEL(SetEvent);
    GET_KERNEL(ResetEvent);
    GET_KERNEL(CloseHandle);
    GET_KERNEL(GetCurrentProcess);
    GET_KERNEL(DuplicateHandle);
    GET_KERNEL(VirtualAlloc);
    GET_KERNEL(VirtualFree);
#undef GET_KERNEL
    if (!pCreateEventW || !pWaitForSingleObject || !pSetEvent || !pResetEvent || !pCloseHandle ||
        !pGetCurrentProcess || !pDuplicateHandle || !pVirtualAlloc || !pVirtualFree)
        ExitProcess(130);
    HANDLE event=pCreateEventW(NULL,TRUE,FALSE,NULL);
    HANDLE start_event=pCreateEventW(NULL,TRUE,FALSE,NULL);
    HANDLE auto_event=pCreateEventW(NULL,FALSE,FALSE,NULL);
    BYTE *commands=pVirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if (!event || !start_event || !auto_event || !commands) ExitProcess(131);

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
    if (submit(&request)!=unsupported || pWaitForSingleObject(event,0)!=WAIT_TIMEOUT)
        ExitProcess(134);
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

    sync.wait=start_event;
    if (pWaitForSingleObject(start_event,0)!=WAIT_TIMEOUT || submit(&request) ||
        pWaitForSingleObject(start_event,0)!=WAIT_OBJECT_0 ||
        pWaitForSingleObject(start_event,0)!=WAIT_OBJECT_0 ||
        pWaitForSingleObject(event,0)!=WAIT_TIMEOUT || !pResetEvent(start_event))
        ExitProcess(142);

    HANDLE self=pGetCurrentProcess(),alias=NULL;
    struct {
        UINT count,pad;
        const UINT *handles;
        UINT flags,contexts;
        const UINT *context_list;
        HANDLE event;
        UINT64 reserved[7];
    } notification={0,0,NULL,2,1,&context,(HANDLE)(UINT_PTR)1,{0}};
    if (signal(&notification)!=invalid_handle) ExitProcess(149);
    if (!pDuplicateHandle(self,auto_event,self,&alias,0,FALSE,DUPLICATE_SAME_ACCESS))
        ExitProcess(150);
    notification.event=alias;
    if (signal(&notification)) ExitProcess(151);
    if (!pCloseHandle(alias)) ExitProcess(153);
    if (pWaitForSingleObject(auto_event,0)!=WAIT_TIMEOUT) ExitProcess(154);
    if (!pSetEvent(event)) ExitProcess(155);
    if (pWaitForSingleObject(auto_event,0)!=WAIT_OBJECT_0) ExitProcess(156);
    if (pWaitForSingleObject(auto_event,0)!=WAIT_TIMEOUT || !pResetEvent(event)) ExitProcess(157);
    /* A late notification still observes completion after the UMD resets its event. */
    notification.event=auto_event;
    if (signal(&notification) || pWaitForSingleObject(auto_event,0)!=WAIT_OBJECT_0)
        ExitProcess(152);
    alias=NULL;
    if (!pDuplicateHandle(self,start_event,self,&alias,0,FALSE,DUPLICATE_SAME_ACCESS) ||
        !alias || alias==start_event)
        ExitProcess(143);
    sync.event=alias;
    if (submit(&request)!=unsupported || pWaitForSingleObject(start_event,0)!=WAIT_TIMEOUT ||
        !pCloseHandle(alias))
        ExitProcess(144);

    sync.event=(HANDLE)(UINT_PTR)1;
    if (submit(&request)!=invalid_handle || pWaitForSingleObject(start_event,0)!=WAIT_TIMEOUT)
        ExitProcess(145);
    sync.event=auto_event;
    if (submit(&request)!=unsupported || pWaitForSingleObject(start_event,0)!=WAIT_TIMEOUT ||
        pWaitForSingleObject(auto_event,0)!=WAIT_TIMEOUT)
        ExitProcess(146);
    sync.event=event;
    sync.wait=(HANDLE)(UINT_PTR)1;
    if (submit(&request)!=invalid_handle || pWaitForSingleObject(event,0)!=WAIT_TIMEOUT)
        ExitProcess(147);
    sync.wait=auto_event;
    if (submit(&request)!=unsupported || pWaitForSingleObject(auto_event,0)!=WAIT_TIMEOUT ||
        pWaitForSingleObject(event,0)!=WAIT_TIMEOUT)
        ExitProcess(148);

    sync.wait=NULL;
    if (submit(&request) || !pSetEvent(event) || pWaitForSingleObject(event,0)!=WAIT_OBJECT_0)
        ExitProcess(140);
    if (!pVirtualFree(commands,0,MEM_RELEASE) || !pCloseHandle(auto_event) ||
        !pCloseHandle(start_event) || !pCloseHandle(event))
        ExitProcess(141);
}
