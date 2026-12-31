static void check_d3d9_buffer_identity(IDirect3DDevice9 *dev)
{
    /* More objects than buckets, without a large PE stack frame. */
    static IDirect3DVertexBuffer9 *buffers[4097];
    for (UINT i=0;i<ARRAYSIZE(buffers);++i)
        if (FAILED(IDirect3DDevice9_CreateVertexBuffer(dev,32,0,0,D3DPOOL_MANAGED,&buffers[i],NULL)))
            ExitProcess(1010);
    /* Force bucket collisions and remove both older and newer objects. */
    for (UINT i=0;i<ARRAYSIZE(buffers);++i) {
        UINT j=(i*83)%ARRAYSIZE(buffers);
        if (FAILED(IDirect3DDevice9_SetStreamSource(dev,0,buffers[j],0,16)) ||
            IDirect3DDevice9_SetIndices(dev,(IDirect3DIndexBuffer9 *)buffers[j])!=D3DERR_INVALIDCALL ||
            IDirect3DVertexBuffer9_Release(buffers[j]) ||
            IDirect3DDevice9_SetStreamSource(dev,0,buffers[j],0,16)!=D3DERR_INVALIDCALL)
            ExitProcess(1011);
    }
    if (FAILED(IDirect3DDevice9_SetStreamSource(dev,0,NULL,0,0)) ||
        IDirect3DDevice9_SetIndices(dev,(IDirect3DIndexBuffer9 *)(UINT_PTR)1)!=D3DERR_INVALIDCALL)
        ExitProcess(1012);
}
