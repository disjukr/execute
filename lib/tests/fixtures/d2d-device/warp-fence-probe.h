static void check_warp_monitored_fence(HMODULE win32u,UINT device,UINT context)
{
    struct {
        UINT device,pad,type,flags;
        UINT64 initial;
        const UINT64 *cpu;
        UINT64 gpu;
        UINT affinity,reserved[9],shared,alignment,handle;
    } fence={.device=device,.type=5,.initial=1};
    kmt_operation create=require(win32u,"NtGdiDdDDICreateSynchronizationObject");
    kmt_operation destroy=require(win32u,"NtGdiDdDDIDestroySynchronizationObject");
    kmt_operation wait=require(win32u,"NtGdiDdDDIWaitForSynchronizationObjectFromCpu");
    kmt_operation signal=require(win32u,"NtGdiDdDDISignalSynchronizationObjectFromGpu2");
    MEMORY_BASIC_INFORMATION info;
    if (create(&fence) || !fence.handle || !fence.cpu || fence.gpu || fence.shared || *fence.cpu!=1 ||
        !VirtualQuery(fence.cpu,&info,sizeof(info)) || info.Protect!=PAGE_READONLY)
        ExitProcess(71);

    UINT64 goal=1;
    struct { UINT device,count; const UINT *handles; const UINT64 *values; HANDLE event; UINT flags; }
        waiter={device,1,&fence.handle,&goal,NULL,0};
    if (wait(&waiter)) ExitProcess(72);
    goal=2;
    if (wait(&waiter)!=(LONG)0xc00000bb) ExitProcess(73);
    struct {
        UINT count,pad;
        const UINT *handles;
        UINT flags,contexts;
        const UINT *context_list;
        const UINT64 *values;
        UINT64 reserved[7];
    } signaller={1,0,&fence.handle,0,1,&context,&goal,{0}};
    if (signal(&signaller) || *fence.cpu!=2 || wait(&waiter)) ExitProcess(74);
    goal=1;
    if (signal(&signaller)!=(LONG)0xc000000d || *fence.cpu!=2) ExitProcess(75);
    if (destroy(&fence.handle) || wait(&waiter)!=(LONG)0xc0000008 ||
        !VirtualQuery(fence.cpu,&info,sizeof(info)) || info.State!=MEM_FREE) ExitProcess(76);
}
