static void check_warp_allocation(HMODULE win32u,UINT device,UINT unrelated_handle,UINT sharing_flags)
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

    static const BYTE runtime_data[104]={0x25,[103]=0x52};
    UINT shared_description[24]={3,32,32,1,65,32,1024,1,1,0,40,1,[22]=0x280080};
    info.handle=0;
    info.private_data=shared_description;
    request.runtime_data=runtime_data;
    request.runtime_size=sizeof(runtime_data);
    request.flags=sharing_flags;
    if (allocate(&request) || !info.handle || !request.resource || info.handle==request.resource ||
        request.share || request.flags!=(sharing_flags|0x4000)) ExitProcess(107);

    kmt_operation configure=require(win32u,"NtGdiDdDDIConfigureSharedResource");
    struct { UINT device,resource; BYTE dwm; HANDLE process; BYTE allow; }
        access={unrelated_handle,request.resource,1,NULL,1};
    if (configure(&access)!=invalid_handle) ExitProcess(124);
    access.device=device;
    if (configure(&access)) ExitProcess(125);
    access.dwm=0;
    access.process=(HANDLE)(INT_PTR)-1;
    if (configure(&access)!=(LONG)0xc00000bb) ExitProcess(126);
    access.dwm=1;
    access.process=NULL;

    locked.allocation=info.handle;
    locked.data=NULL;
    if (lock(&locked) || !locked.data || locked.gpu_address || locked.data[0] || locked.data[1023])
        ExitProcess(108);
    locked.data[0]=0x39;
    locked.data[1023]=0x93;
    deleted.resource=request.resource;
    deleted.allocations=NULL;
    deleted.count=0;
    deleted.flags=0;
    if (destroy(&deleted)!=invalid_parameter || unlock(&release)) ExitProcess(109);

    LONG (WINAPI *share)(UINT,const UINT *,void *,DWORD,HANDLE *)=
        (void *)require(win32u,"NtGdiDdDDIShareObjects");
    kmt_operation query=require(win32u,"NtGdiDdDDIQueryResourceInfoFromNtHandle");
    kmt_operation open=require(win32u,"NtGdiDdDDIOpenResourceFromNtHandle");
    BOOL (WINAPI *close_handle)(HANDLE)=(void *)GetProcAddress(LoadLibraryW(L"kernel32.dll"),"CloseHandle");
    HANDLE nt_handle=NULL;
    if (!close_handle || share(1,&request.resource,NULL,GENERIC_ALL,&nt_handle) || !nt_handle)
        ExitProcess(111);

    struct {
        UINT device;
        HANDLE handle;
        void *runtime_data;
        UINT runtime_size,total_size,resource_size,count;
    } queried={.device=device,.handle=nt_handle};
    if (query(&queried) || queried.count!=1 || queried.resource_size ||
        queried.runtime_size!=sizeof(runtime_data) || queried.total_size!=sizeof(shared_description))
        ExitProcess(112);
    BYTE runtime_copy[sizeof(runtime_data)]={0};
    queried.runtime_data=runtime_copy;
    if (query(&queried) || queried.runtime_size!=sizeof(runtime_data)) ExitProcess(113);
    for (unsigned i=0;i<sizeof(runtime_data);++i)
        if (runtime_copy[i]!=runtime_data[i]) ExitProcess(113);

    struct {
        UINT handle;
        const void *private_data;
        UINT private_size;
        UINT64 gpu_address,reserved[6];
    } opened_allocation={0};
    UINT driver_copy[ARRAYSIZE(shared_description)]={0};
    struct {
        UINT device;
        HANDLE handle;
        UINT count;
        void *allocations;
        UINT runtime_size;
        void *runtime_data;
        UINT resource_size;
        void *resource_data;
        UINT total_size;
        void *total_data;
        UINT resource,mutex;
        void *mutex_data;
        UINT mutex_size,sync;
    } opened={.device=device,.handle=nt_handle,.count=1,.allocations=&opened_allocation,
              .runtime_size=sizeof(runtime_copy),.runtime_data=runtime_copy,
              .total_size=sizeof(driver_copy),.total_data=driver_copy};
    _Static_assert(sizeof(queried)==40 && sizeof(opened)==104 && sizeof(opened_allocation)==80,
                   "AMD64 WARP NT resource descriptors");

    for (unsigned attempt=0;attempt<2;++attempt) {
        runtime_copy[0]=0;
        driver_copy[0]=0;
        opened.resource=opened_allocation.handle=0;
        if (open(&opened) || !opened.resource || !opened_allocation.handle ||
            opened.resource==request.resource || opened_allocation.handle==info.handle ||
            opened.resource==opened_allocation.handle || opened.mutex || opened.sync ||
            opened.total_size!=sizeof(driver_copy) || opened_allocation.private_data!=driver_copy ||
            opened_allocation.private_size!=sizeof(driver_copy) || opened_allocation.gpu_address)
            ExitProcess(114);
        for (unsigned i=0;i<sizeof(runtime_data);++i)
            if (runtime_copy[i]!=runtime_data[i]) ExitProcess(115);
        for (unsigned i=0;i<ARRAYSIZE(driver_copy);++i)
            if (driver_copy[i]!=shared_description[i]) ExitProcess(116);
        deleted.resource=opened.resource;
        if (!attempt) {
            if (destroy(&deleted)) ExitProcess(117);
            deleted.resource=request.resource;
            locked.data=NULL;
            if (destroy(&deleted) || destroy(&deleted)!=invalid_handle ||
                lock(&locked)!=invalid_handle || locked.data || unlock(&release)!=invalid_handle)
                ExitProcess(110);
        }
    }

    access.allow=0;
    access.resource=opened.resource;
    if (configure(&access)) ExitProcess(127);
    locked.allocation=opened_allocation.handle;
    release.allocations=&opened_allocation.handle;
    if (lock(&locked) || !locked.data || locked.data[0]!=0x39 || locked.data[1023]!=0x93 ||
        unlock(&release)) ExitProcess(118);
    const BYTE *shared_view=locked.data;
    if (!close_handle(nt_handle) || query(&queried)!=invalid_handle ||
        open(&opened)!=invalid_handle) ExitProcess(119);
    locked.data=NULL;
    if (lock(&locked) || !locked.data || locked.data[0]!=0x39 || locked.data[1023]!=0x93 ||
        unlock(&release)) ExitProcess(121);
    locked.data=NULL;
    if (destroy(&deleted) || destroy(&deleted)!=invalid_handle ||
        lock(&locked)!=invalid_handle || locked.data || unlock(&release)!=invalid_handle ||
        !VirtualQuery(shared_view,&view,sizeof(view)) || view.State!=MEM_FREE)
        ExitProcess(120);

    /* Reverse the release order. The last NT close now owns cleanup. */
    request.resource=info.handle=0;
    request.flags=sharing_flags;
    if (allocate(&request) || share(1,&request.resource,NULL,GENERIC_ALL,&nt_handle)) ExitProcess(122);
    HANDLE surface=NULL,token=NULL;
    if (sharing_flags==0x57) {
        LONG (WINAPI *create_surface)(void *,DWORD,HANDLE *)=
            (void *)require(win32u,"NtCreateCompositionSurfaceHandle");
        LONG (WINAPI *bind)(HANDLE,UINT,void *,void *,const UINT64 *,void *)=
            (void *)require(win32u,"NtBindCompositionSurface");
        UINT64 kind=2;
        static UINT64 descriptor[0x518/8];
        descriptor[0xa0/8]=(UINT_PTR)nt_handle;
        access.resource=request.resource;
        access.allow=1;
        if (configure(&access) || create_surface(NULL,3,&surface) || !surface) ExitProcess(128);
        if (!bind(nt_handle,1,NULL,NULL,&kind,descriptor) || descriptor[0]) ExitProcess(129);
        if (!bind(surface,1,NULL,NULL,&kind,descriptor) || descriptor[0]) ExitProcess(133);
        descriptor[0xa8/8]=EXECUTE_WARP_LUID;
        if (!bind(nt_handle,1,NULL,NULL,&kind,descriptor) || descriptor[0]) ExitProcess(134);
        if (bind(surface,1,NULL,NULL,&kind,descriptor) || !descriptor[0] || kind!=2) ExitProcess(130);
        LONG (WINAPI *create_token)(const UINT64 *,UINT,UINT,const UINT64 *,UINT64 *,HANDLE *)=
            (void *)require(win32u,"NtTokenManagerCreateCompositionTokenHandle");
        UINT64 update[3]={(UINT_PTR)nt_handle,0x100000000ULL,0x1000000027ULL},id=0;
        if (!create_token(update,1,1,descriptor+0xa8/8,&id,&token) || token) ExitProcess(135);
        /* Multiple dirty rectangles can share one atlas presentation. */
        UINT64 rects[6]={(UINT_PTR)surface,0,0x100000001ULL,(UINT_PTR)nt_handle,1,0x100000002ULL};
        if (!create_token(rects,2,1,descriptor+0xa8/8,&id,&token) || token) ExitProcess(141);
        if (!create_token(rects,2,2,descriptor+0xa8/8,&id,&token) || token) ExitProcess(144);
        rects[3]=(UINT_PTR)surface;
        if (create_token(rects,2,1,descriptor+0xa8/8,&id,&token) || !token || !id) ExitProcess(142);
        if (!close_handle(token)) ExitProcess(143);
        token=NULL;
        update[0]=(UINT_PTR)surface;
        if (create_token(update,1,1,descriptor+0xa8/8,&id,&token) || !token || !id) ExitProcess(136);
        LONG (WINAPI *present)(void *)=(void *)require(win32u,"NtGdiDdDDIPresent");
        /* AMD64 D3DKMT_PRESENT, redirected composition with one source. */
        static UINT64 frame[48];
        frame[0]=request.device;
        frame[2]=(UINT64)info.handle<<32;
        frame[11]=0x8000;
        frame[45]=7;
        frame[47]=(UINT_PTR)surface;
        if (!present(frame)) ExitProcess(138);
        frame[47]=(UINT_PTR)token;
        if (present(frame) || !present(frame)) ExitProcess(139);
        LONG (WINAPI *unbind)(HANDLE,UINT)=(void *)require(win32u,"NtUnBindCompositionSurface");
        /* DComp's rectangle order can differ from the representative
         * allocation chosen by D3D11. Pin a second, independent backing. */
        HANDLE second=NULL,group=NULL,shared=NULL;
        __typeof__(info) extra=info;
        __typeof__(request) pair=request;
        pair.allocation_info=&extra;
        pair.resource=extra.handle=0;
        pair.flags=sharing_flags;
        if (allocate(&pair) || share(1,&pair.resource,NULL,GENERIC_ALL,&shared)) ExitProcess(148);
        access.resource=pair.resource;
        descriptor[0xa0/8]=(UINT_PTR)shared;
        if (configure(&access) || create_surface(NULL,3,&second) ||
            bind(second,1,NULL,NULL,&kind,descriptor)) ExitProcess(145);
        rects[0]=(UINT_PTR)second;
        rects[3]=(UINT_PTR)surface;
        if (create_token(rects,2,2,descriptor+0xa8/8,&id,&group) || !group ||
            unbind(second,1) || !close_handle(second)) ExitProcess(146);
        deleted.resource=pair.resource;
        if (destroy(&deleted) || !close_handle(shared)) ExitProcess(149);
        frame[47]=(UINT_PTR)group;
        if (present(frame) || !present(frame) || !close_handle(group)) ExitProcess(147);
        HANDLE other=NULL;
        if (!unbind(surface,2) || !unbind(nt_handle,1) || unbind(surface,1) ||
            !create_token(update,1,1,descriptor+0xa8/8,&id,&other) || other) ExitProcess(140);
    }
    locked.allocation=info.handle;
    release.allocations=&info.handle;
    deleted.resource=request.resource;
    if (lock(&locked) || unlock(&release) || destroy(&deleted) ||
        !VirtualQuery(locked.data,&view,sizeof(view)) || view.State==MEM_FREE ||
        !close_handle(nt_handle) || !VirtualQuery(locked.data,&view,sizeof(view))) ExitProcess(123);
    if (surface && (view.State==MEM_FREE || !close_handle(surface) ||
        !VirtualQuery(locked.data,&view,sizeof(view)))) ExitProcess(131);
    if (token && (view.State==MEM_FREE || !close_handle(token) ||
        !VirtualQuery(locked.data,&view,sizeof(view)))) ExitProcess(137);
    if (view.State!=MEM_FREE) ExitProcess(132);
}
