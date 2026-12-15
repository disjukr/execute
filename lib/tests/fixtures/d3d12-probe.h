/* Validate the D3D12 queue independently of any external compiler or EXE. */
#include <d3d12.h>
static void check_d3d12(void)
{
    HMODULE dll=LoadLibraryW(L"d3d12.dll");
    CHECK(dll);
    __typeof__(&D3D12CreateDevice) create=(void *)GetProcAddress(dll,"D3D12CreateDevice");
    __typeof__(&D3D12SerializeRootSignature) serialize=(void *)GetProcAddress(dll,"D3D12SerializeRootSignature");
    ID3D12Device *device=NULL;
    CHECK(serialize && create && create(NULL,D3D_FEATURE_LEVEL_11_0,&IID_ID3D12Device,(void **)&device)==S_OK);
    CHECK(ID3D12Device_GetNodeCount(device)==1);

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
    CHECK(!ID3D12Fence_Release(fence) && !ID3D12GraphicsCommandList_Release(list) &&
        !ID3D12CommandAllocator_Release(allocator) && !ID3D12CommandQueue_Release(queue));
    CHECK(!ID3D12Device_Release(device));
}
