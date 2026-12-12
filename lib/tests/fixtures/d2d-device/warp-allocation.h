static void check_warp_allocation(HMODULE win32u,UINT device,UINT unrelated_handle)
{
    kmt_operation allocate=require(win32u,"NtGdiDdDDICreateAllocation");
    kmt_operation lock=require(win32u,"NtGdiDdDDILock");
    kmt_operation unlock=require(win32u,"NtGdiDdDDIUnlock");
    kmt_operation destroy=require(win32u,"NtGdiDdDDIDestroyAllocation2");
    const LONG invalid_parameter=(LONG)0xc000000d,invalid_handle=(LONG)0xc0000008;
    enum { bytes=0x1008 };
    UINT description[24]={1,bytes,1,1,0,bytes,bytes,1,1,[22]=0x80};
    struct {
        UINT handle,pad;
        void *system_memory,*private_data;
        UINT private_size,source,flags,pad2;
    } info={.private_data=description,.private_size=sizeof(description)};
    struct {
        UINT device,resource,share,pad;
        const void *runtime_data;
        UINT runtime_size,pad2;
        void *driver_data;
        UINT driver_size,count;
        void *allocation_info;
        UINT flags,pad3;
        void *runtime_resource;
    } request={.device=device,.count=1,.allocation_info=&info};
    description[6]=0;
    if (allocate(&request)!=invalid_parameter || info.handle) ExitProcess(76);
    description[6]=bytes;
    if (allocate(&request) || !info.handle || request.flags!=0x4000) ExitProcess(77);

    struct {
        UINT device,allocation,private_data,count;
        void *pages;
        BYTE *data;
        UINT flags,pad;
        UINT64 gpu_address;
    } locked={.device=unrelated_handle,.allocation=info.handle,.flags=0xc};
    if (lock(&locked)!=invalid_handle || locked.data) ExitProcess(78);
    locked.device=device;
    if (lock(&locked) || !locked.data || locked.gpu_address || locked.data[0] || locked.data[bytes-1])
        ExitProcess(79);
    locked.data[0]=0x24;
    locked.data[bytes-1]=0x42;
    struct { UINT device,count; const UINT *allocations; } release={device,1,&info.handle};
    if (unlock(&release) || unlock(&release)!=invalid_parameter) ExitProcess(80);
    locked.data=NULL;
    if (lock(&locked) || !locked.data || locked.data[0]!=0x24 || locked.data[bytes-1]!=0x42 ||
        unlock(&release)) ExitProcess(81);

    struct { UINT device,resource; const UINT *allocations; UINT count,flags; }
        deleted={device,0,&info.handle,1,1};
    MEMORY_BASIC_INFORMATION view;
    if (destroy(&deleted) || destroy(&deleted)!=invalid_handle || lock(&locked)!=invalid_handle ||
        !VirtualQuery(locked.data,&view,sizeof(view)) || view.State!=MEM_FREE) ExitProcess(82);

    static const BYTE runtime_data[104]={0};
    UINT shared_description[24]={3,32,32,1,65,32,1024,1,1,0,40,1,[22]=0x280080};
    info.handle=0;
    info.private_data=shared_description;
    request.runtime_data=runtime_data;
    request.runtime_size=sizeof(runtime_data);
    request.flags=0x43; /* CreateResource | CreateShared | NtSecuritySharing */
    if (allocate(&request) || !info.handle || !request.resource || info.handle==request.resource ||
        request.share || request.flags!=0x4043) ExitProcess(107);

    locked.allocation=info.handle;
    locked.data=NULL;
    if (lock(&locked) || !locked.data || locked.gpu_address || locked.data[0] || locked.data[1023])
        ExitProcess(108);
    deleted.resource=request.resource;
    deleted.allocations=NULL;
    deleted.count=0;
    deleted.flags=0;
    if (destroy(&deleted)!=invalid_parameter || unlock(&release)) ExitProcess(109);

    const BYTE *shared_view=locked.data;
    locked.data=NULL;
    if (destroy(&deleted) || destroy(&deleted)!=invalid_handle ||
        lock(&locked)!=invalid_handle || locked.data || unlock(&release)!=invalid_handle ||
        !VirtualQuery(shared_view,&view,sizeof(view)) || view.State!=MEM_FREE)
        ExitProcess(110);
}
