/* Validate the D3D12 queue independently of any external compiler or EXE. */
#include <d3d12.h>
static void check_d3d12_layout(ID3D12Device *device)
{
    D3D12_RESOURCE_DESC desc={.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D,
        .Width=257,.Height=133,.DepthOrArraySize=1,.MipLevels=2,.Format=DXGI_FORMAT_R8G8B8A8_UNORM,
        .SampleDesc={1,0},.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN};
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT placed[2];
    UINT rows[2];
    UINT64 bytes[2],size;
    ID3D12Device_GetCopyableFootprints(device,&desc,0,2,512,placed,rows,bytes,&size);
    CHECK(placed[0].Offset==512 && rows[0]==133 && bytes[0]==1028 && placed[0].Footprint.RowPitch==1280);
    CHECK(placed[1].Offset==512+170496 && rows[1]==66 && bytes[1]==512 && placed[1].Footprint.RowPitch==512);
    CHECK(size==170496+66*512);
    ID3D12Device_GetCopyableFootprints(device,&desc,1,2,0,placed,rows,bytes,&size);
    CHECK(size==~0ull && placed[0].Offset==~0ull && rows[1]==~0u && bytes[1]==~0ull);
    desc.Format=DXGI_FORMAT_BC1_UNORM;
    desc.Width=12;
    desc.Height=8;
    ID3D12Device_GetCopyableFootprints(device,&desc,0,1,0,placed,rows,bytes,&size);
    CHECK(rows[0]==2 && bytes[0]==24 && size==280 && placed[0].Footprint.RowPitch==256);
    desc.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
    desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    desc.MipLevels=1;
    ID3D12Device_GetCopyableFootprints(device,&desc,0,2,0,placed,rows,bytes,&size);
    CHECK(bytes[0]==48 && bytes[1]==12 && placed[0].Footprint.RowPitch==512 &&
        placed[1].Offset==4096 && placed[1].Footprint.Format==DXGI_FORMAT_R8_TYPELESS);
}
static void check_d3d12_readback(ID3D12Device *device,ID3D12CommandQueue *queue,
        ID3D12CommandAllocator *allocator,ID3D12GraphicsCommandList *list,ID3D12Fence *fence)
{
    D3D12_DESCRIPTOR_HEAP_DESC hd={.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV,.NumDescriptors=1};
    ID3D12DescriptorHeap *heap;
    CHECK(ID3D12Device_CreateDescriptorHeap(device,&hd,&IID_ID3D12DescriptorHeap,(void **)&heap)==S_OK);
    D3D12_CPU_DESCRIPTOR_HANDLE view;
    heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap,&view);
    D3D12_HEAP_PROPERTIES hp={.Type=D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC desc={.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D,
        .Width=259,.Height=137,.DepthOrArraySize=1,.MipLevels=1,.Format=DXGI_FORMAT_R8G8B8A8_UNORM,
        .SampleDesc={1,0},.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET};
    ID3D12Resource *color,*read;
    CHECK(ID3D12Device_CreateCommittedResource(device,&hp,0,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,
        NULL,&IID_ID3D12Resource,(void **)&color)==S_OK);
    ID3D12Device_CreateRenderTargetView(device,color,NULL,view);
    D3D12_TEXTURE_COPY_LOCATION src={.pResource=color,.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
    D3D12_TEXTURE_COPY_LOCATION dst={.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
    UINT64 span;
    ID3D12Device_GetCopyableFootprints(device,&desc,0,1,512,&dst.PlacedFootprint,NULL,NULL,&span);
    CHECK(span==136*1280+259*4 && dst.PlacedFootprint.Footprint.RowPitch==1280);
    hp.Type=D3D12_HEAP_TYPE_READBACK;
    desc=(D3D12_RESOURCE_DESC){.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER,.Width=512+span,
        .Height=1,.DepthOrArraySize=1,.MipLevels=1,.SampleDesc={1,0},.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR};
    CHECK(FAILED(ID3D12Device_CreateCommittedResource(device,&hp,0,&desc,D3D12_RESOURCE_STATE_COPY_SOURCE,
        NULL,&IID_ID3D12Resource,(void **)&read)) && !read);
    CHECK(ID3D12Device_CreateCommittedResource(device,&hp,0,&desc,D3D12_RESOURCE_STATE_COPY_DEST,
        NULL,&IID_ID3D12Resource,(void **)&read)==S_OK);
    dst.pResource=read;
    D3D12_RANGE range={0,desc.Width};
    BYTE *pixels;
    CHECK(ID3D12Resource_Map(read,0,&range,(void **)&pixels)==S_OK && pixels);
    D3D12_RESOURCE_BARRIER barrier={.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
        .Transition={color,0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE}};
    D3D12_BOX part={2,3,0,17,22,1};
    FLOAT red[]={1,0,0,1},blue[]={0,0,1,1};
    for (UINT n=0;n<2;n++) {
        CHECK(ID3D12CommandAllocator_Reset(allocator)==S_OK);
        CHECK(ID3D12GraphicsCommandList_Reset(list,allocator,NULL)==S_OK);
        ID3D12GraphicsCommandList_ClearRenderTargetView(list,view,n ? blue : red,0,NULL);
        barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;
        ID3D12GraphicsCommandList_ResourceBarrier(list,1,&barrier);
        ID3D12GraphicsCommandList_CopyTextureRegion(list,&dst,n ? 7 : 0,n ? 9 : 0,0,&src,n ? &part : NULL);
        barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_COPY_SOURCE;
        barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_RENDER_TARGET;
        ID3D12GraphicsCommandList_ResourceBarrier(list,1,&barrier);
        CHECK(ID3D12GraphicsCommandList_Close(list)==S_OK);
        ID3D12CommandList *lists[]={(ID3D12CommandList *)list};
        ID3D12CommandQueue_ExecuteCommandLists(queue,1,lists);
        CHECK(ID3D12Device_GetDeviceRemovedReason(device)==S_OK);
        CHECK(ID3D12CommandQueue_Signal(queue,fence,0x200000000ull+n)==S_OK);
        CHECK(ID3D12Fence_GetCompletedValue(fence)==0x200000000ull+n);
        for (UINT y=0;y<137;y++) {
            UINT *row=(UINT *)(pixels+512+1280*y);
            for (UINT x=0;x<259;x++)
                CHECK(row[x]==(n && x>=7 && x<22 && y>=9 && y<28 ? 0xffff0000u : 0xff0000ffu));
        }
    }
    range.End=0;
    ID3D12Resource_Unmap(read,0,&range);
    /* An out-of-bounds footprint and a misaligned placement must fail recording. */
    CHECK(ID3D12GraphicsCommandList_Reset(list,allocator,NULL)==S_OK);
    dst.PlacedFootprint.Offset+=512;
    ID3D12GraphicsCommandList_CopyTextureRegion(list,&dst,0,0,0,&src,NULL);
    CHECK(ID3D12GraphicsCommandList_Close(list)==E_INVALIDARG);
    CHECK(ID3D12GraphicsCommandList_Reset(list,allocator,NULL)==S_OK);
    dst.PlacedFootprint.Offset=4;
    ID3D12GraphicsCommandList_CopyTextureRegion(list,&dst,0,0,0,&src,NULL);
    CHECK(ID3D12GraphicsCommandList_Close(list)==E_INVALIDARG);
    CHECK(!ID3D12DescriptorHeap_Release(heap));
    CHECK(!ID3D12Resource_Release(read) && !ID3D12Resource_Release(color));
}

static void check_d3d12(void)
{
    HMODULE dll=LoadLibraryW(L"d3d12.dll");
    CHECK(dll);
    __typeof__(&D3D12CreateDevice) create=(void *)GetProcAddress(dll,"D3D12CreateDevice");
    __typeof__(&D3D12SerializeRootSignature) serialize=(void *)GetProcAddress(dll,"D3D12SerializeRootSignature");
    ID3D12Device *device=NULL;
    CHECK(serialize && create && create(NULL,D3D_FEATURE_LEVEL_11_0,&IID_ID3D12Device,(void **)&device)==S_OK);
    CHECK(ID3D12Device_GetNodeCount(device)==1);
    check_d3d12_layout(device);

    D3D12_ROOT_PARAMETER rp={.ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV};
    D3D12_ROOT_SIGNATURE_DESC desc={.NumParameters=1,.pParameters=&rp};
    ID3DBlob *blob=NULL;
    CHECK(serialize(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,NULL)==S_OK);
    UINT *words=ID3D10Blob_GetBufferPointer(blob);
    SIZE_T size=ID3D10Blob_GetBufferSize(blob);
    CHECK(size==88 && words[0]==0x43425844 && words[6]==size && words[9]==0x30535452);
    ID3D12RootSignature *root=NULL;
    CHECK(ID3D12Device_CreateRootSignature(device,0,words,size,&IID_ID3D12RootSignature,(void **)&root)==S_OK);
    CHECK(ID3D12RootSignature_Release(root)==0);
    words[1]^=1;
    CHECK(ID3D12Device_CreateRootSignature(device,0,words,size,&IID_ID3D12RootSignature,(void **)&root)==E_INVALIDARG && !root);
    ID3D10Blob_Release(blob);

    ID3D12CommandQueue *queue=NULL;
    D3D12_COMMAND_QUEUE_DESC qd={.Type=D3D12_COMMAND_LIST_TYPE_DIRECT};
    CHECK(ID3D12Device_CreateCommandQueue(device,&qd,&IID_ID3D12CommandQueue,(void **)&queue)==S_OK);
    ID3D12CommandAllocator *allocator=NULL;
    CHECK(ID3D12Device_CreateCommandAllocator(device,qd.Type,&IID_ID3D12CommandAllocator,(void **)&allocator)==S_OK);
    ID3D12GraphicsCommandList *list=NULL;
    CHECK(ID3D12Device_CreateCommandList(device,0,qd.Type,allocator,NULL,&IID_ID3D12GraphicsCommandList,(void **)&list)==S_OK);
    CHECK(FAILED(ID3D12CommandAllocator_Reset(allocator)));
    CHECK(ID3D12GraphicsCommandList_Close(list)==S_OK && FAILED(ID3D12GraphicsCommandList_Close(list)));
    CHECK(ID3D12CommandAllocator_Reset(allocator)==S_OK);
    CHECK(ID3D12GraphicsCommandList_Reset(list,allocator,NULL)==S_OK);
    CHECK(ID3D12GraphicsCommandList_Close(list)==S_OK);
    ID3D12CommandList *lists[]={(ID3D12CommandList *)list};
    ID3D12CommandQueue_ExecuteCommandLists(queue,1,lists);
    CHECK(ID3D12Device_GetDeviceRemovedReason(device)==S_OK);
    ID3D12Fence *fence=NULL;
    HANDLE event=CreateEventW(NULL,FALSE,FALSE,NULL);
    CHECK(event && ID3D12Device_CreateFence(device,0,0,&IID_ID3D12Fence,(void **)&fence)==S_OK);
    UINT64 value=0x100000001ull;
    CHECK(ID3D12Fence_SetEventOnCompletion(fence,value,event)==S_OK);
    CHECK(WaitForSingleObject(event,0)==WAIT_TIMEOUT);
    CHECK(ID3D12CommandQueue_Signal(queue,fence,value)==S_OK);
    CHECK(WaitForSingleObject(event,1000)==WAIT_OBJECT_0 && ID3D12Fence_GetCompletedValue(fence)==value);
    CloseHandle(event);
    check_d3d12_readback(device,queue,allocator,list,fence);
    CHECK(!ID3D12Fence_Release(fence) && !ID3D12GraphicsCommandList_Release(list) &&
        !ID3D12CommandAllocator_Release(allocator) && !ID3D12CommandQueue_Release(queue));
    CHECK(!ID3D12Device_Release(device));
}
