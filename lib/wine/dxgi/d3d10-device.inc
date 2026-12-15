/* SPDX-License-Identifier: LGPL-2.1-or-later
 * ID3D10Device combines device and immediate context operations. Use the
 * same validation, allocations and draw path as the D3D11 interfaces. */
static ID3D11Device *d10_device(ID3D10Device *i) { return &d10_impl(i)->d3d_iface; }
static ID3D11DeviceContext *d10_context(ID3D10Device *i) { return &d10_impl(i)->immediate.iface; }
static HRESULT WINAPI d10_QueryInterface(ID3D10Device *i,REFIID id,void **out)
{ return d3d_device_QueryInterface(d10_device(i),id,out); }
static ULONG WINAPI d10_AddRef(ID3D10Device *i) { return d3d_device_AddRef(d10_device(i)); }
static ULONG WINAPI d10_Release(ID3D10Device *i) { return d3d_device_Release(d10_device(i)); }
static HRESULT WINAPI d10_GetDeviceRemovedReason(ID3D10Device *i)
{ return d3d_device_GetDeviceRemovedReason(d10_device(i)); }
static UINT WINAPI d10_GetCreationFlags(ID3D10Device *i)
{ return d3d_device_GetCreationFlags(d10_device(i)); }
static HRESULT WINAPI d10_CheckFormatSupport(ID3D10Device *i,DXGI_FORMAT format,UINT *flags)
{ return d3d_device_CheckFormatSupport(d10_device(i),format,flags); }
D3D_PRIVATE_METHODS(d10,ID3D10Device)

#define D10_CREATE(T,...) do { \
    ID3D11##T *result=NULL; \
    HRESULT hr=d3d_device_Create##T(d10_device(i),__VA_ARGS__,out?&result:NULL); \
    if (out) *out=as10_##T(result); \
    return hr; \
} while (0)

_Static_assert(sizeof(D3D10_SUBRESOURCE_DATA)==sizeof(D3D11_SUBRESOURCE_DATA),"subresource ABI");
static HRESULT WINAPI d10_CreateBuffer(ID3D10Device *i,const D3D10_BUFFER_DESC *desc,
        const D3D10_SUBRESOURCE_DATA *data,ID3D10Buffer **out)
{
    if (out) *out=NULL;
    if (!desc) return E_INVALIDARG;
    D3D11_BUFFER_DESC d={desc->ByteWidth,(D3D11_USAGE)desc->Usage,desc->BindFlags,desc->CPUAccessFlags,
        d3d11_resource_misc_flags_from_d3d10_resource_misc_flags(desc->MiscFlags),0};
    D10_CREATE(Buffer,&d,(const D3D11_SUBRESOURCE_DATA *)data);
}
static HRESULT WINAPI d10_CreateTexture2D(ID3D10Device *i,const D3D10_TEXTURE2D_DESC *desc,
        const D3D10_SUBRESOURCE_DATA *data,ID3D10Texture2D **out)
{
    if (out) *out=NULL;
    if (!desc) return E_INVALIDARG;
    D3D11_TEXTURE2D_DESC d;
    memcpy(&d,desc,sizeof(d));
    d.MiscFlags=d3d11_resource_misc_flags_from_d3d10_resource_misc_flags(desc->MiscFlags);
    D10_CREATE(Texture2D,&d,(const D3D11_SUBRESOURCE_DATA *)data);
}
static HRESULT WINAPI d10_CreateRenderTargetView(ID3D10Device *i,ID3D10Resource *r,
        const D3D10_RENDER_TARGET_VIEW_DESC *desc,ID3D10RenderTargetView **out)
{ D10_CREATE(RenderTargetView,as11_resource(r),(const D3D11_RENDER_TARGET_VIEW_DESC *)desc); }
static HRESULT WINAPI d10_CreateDepthStencilView(ID3D10Device *i,ID3D10Resource *r,
        const D3D10_DEPTH_STENCIL_VIEW_DESC *desc,ID3D10DepthStencilView **out)
{
    D3D11_DEPTH_STENCIL_VIEW_DESC d={0};
    if (desc) {
        d.Format=desc->Format;
        d.ViewDimension=(D3D11_DSV_DIMENSION)desc->ViewDimension;
        d.Texture2D.MipSlice=desc->Texture2D.MipSlice;
    }
    D10_CREATE(DepthStencilView,as11_resource(r),desc?&d:NULL);
}
static HRESULT WINAPI d10_CreateVertexShader(ID3D10Device *i,const void *code,SIZE_T len,ID3D10VertexShader **out)
{ D10_CREATE(VertexShader,code,len,NULL); }
static HRESULT WINAPI d10_CreatePixelShader(ID3D10Device *i,const void *code,SIZE_T len,ID3D10PixelShader **out)
{ D10_CREATE(PixelShader,code,len,NULL); }
static HRESULT WINAPI d10_CreateInputLayout(ID3D10Device *i,const D3D10_INPUT_ELEMENT_DESC *elems,
        UINT count,const void *code,SIZE_T len,ID3D10InputLayout **out)
{
    _Static_assert(sizeof(*elems)==sizeof(D3D11_INPUT_ELEMENT_DESC),"input element ABI");
    D10_CREATE(InputLayout,(const D3D11_INPUT_ELEMENT_DESC *)elems,count,code,len);
}
static HRESULT WINAPI d10_CreateRasterizerState(ID3D10Device *i,const D3D10_RASTERIZER_DESC *d,ID3D10RasterizerState **out)
{ D10_CREATE(RasterizerState,(const D3D11_RASTERIZER_DESC *)d); }
static HRESULT WINAPI d10_CreateDepthStencilState(ID3D10Device *i,const D3D10_DEPTH_STENCIL_DESC *d,ID3D10DepthStencilState **out)
{ D10_CREATE(DepthStencilState,(const D3D11_DEPTH_STENCIL_DESC *)d); }
static HRESULT WINAPI d10_CreateSamplerState(ID3D10Device *i,const D3D10_SAMPLER_DESC *d,ID3D10SamplerState **out)
{ D10_CREATE(SamplerState,(const D3D11_SAMPLER_DESC *)d); }
static HRESULT WINAPI d10_CreateBlendState(ID3D10Device *i,const D3D10_BLEND_DESC *d,ID3D10BlendState **out)
{
    if (out) *out=NULL;
    if (!d) return E_INVALIDARG;
    D3D11_BLEND_DESC blend={.AlphaToCoverageEnable=d->AlphaToCoverageEnable};
    for (UINT j=0;j<8;j++) {
        if (d->BlendEnable[j]!=d->BlendEnable[0] || d->RenderTargetWriteMask[j]!=d->RenderTargetWriteMask[0])
            blend.IndependentBlendEnable=TRUE;
        blend.RenderTarget[j]=(D3D11_RENDER_TARGET_BLEND_DESC){d->BlendEnable[j],
            (D3D11_BLEND)d->SrcBlend,(D3D11_BLEND)d->DestBlend,(D3D11_BLEND_OP)d->BlendOp,
            (D3D11_BLEND)d->SrcBlendAlpha,(D3D11_BLEND)d->DestBlendAlpha,(D3D11_BLEND_OP)d->BlendOpAlpha,
            d->RenderTargetWriteMask[j]};
    }
    D10_CREATE(BlendState,&blend);
}
#undef D10_CREATE

static void WINAPI d10_IASetInputLayout(ID3D10Device *i,ID3D10InputLayout *layout)
{ d3d_context_IASetInputLayout(d10_context(i),as11_InputLayout(layout)); }
static void WINAPI d10_IASetPrimitiveTopology(ID3D10Device *i,D3D10_PRIMITIVE_TOPOLOGY topology)
{ d3d_context_IASetPrimitiveTopology(d10_context(i),(D3D11_PRIMITIVE_TOPOLOGY)topology); }
static void WINAPI d10_IASetVertexBuffers(ID3D10Device *i,UINT start,UINT count,ID3D10Buffer *const *buffers,
        const UINT *strides,const UINT *offsets)
{
    if (!buffers || count!=1) return;
    ID3D11Buffer *b=as11_Buffer(buffers[0]);
    d3d_context_IASetVertexBuffers(d10_context(i),start,count,&b,strides,offsets);
}
static void WINAPI d10_IASetIndexBuffer(ID3D10Device *i,ID3D10Buffer *b,DXGI_FORMAT format,UINT offset)
{ d3d_context_IASetIndexBuffer(d10_context(i),as11_Buffer(b),format,offset); }
static void WINAPI d10_VSSetShader(ID3D10Device *i,ID3D10VertexShader *shader)
{ d3d_context_VSSetShader(d10_context(i),as11_VertexShader(shader),NULL,0); }
static void WINAPI d10_PSSetShader(ID3D10Device *i,ID3D10PixelShader *shader)
{ d3d_context_PSSetShader(d10_context(i),as11_PixelShader(shader),NULL,0); }
static void d10_set_constants(ID3D10Device *i,UINT stage,UINT start,UINT count,ID3D10Buffer *const *buffers)
{
    if (count>CONSTANT_SLOTS || !buffers) return;
    ID3D11Buffer *converted[CONSTANT_SLOTS];
    for (UINT j=0;j<count;j++) converted[j]=as11_Buffer(buffers[j]);
    set_constants(&d10_impl(i)->immediate,stage,start,count,converted);
}
static void WINAPI d10_VSSetConstantBuffers(ID3D10Device *i,UINT start,UINT count,ID3D10Buffer *const *buffers)
{ d10_set_constants(i,0,start,count,buffers); }
static void WINAPI d10_PSSetConstantBuffers(ID3D10Device *i,UINT start,UINT count,ID3D10Buffer *const *buffers)
{ d10_set_constants(i,1,start,count,buffers); }
static void WINAPI d10_PSSetSamplers(ID3D10Device *i,UINT start,UINT count,ID3D10SamplerState *const *states)
{
    ID3D11SamplerState *converted[2];
    if (count>2 || !states) return;
    for (UINT j=0;j<count;j++) converted[j]=as11_SamplerState(states[j]);
    d3d_context_PSSetSamplers(d10_context(i),start,count,converted);
}
static void WINAPI d10_OMSetRenderTargets(ID3D10Device *i,UINT count,ID3D10RenderTargetView *const *views,
        ID3D10DepthStencilView *dsv)
{
    if (count>1 || (count && !views)) return;
    ID3D11RenderTargetView *v=count?as11_RenderTargetView(views[0]):NULL;
    d3d_context_OMSetRenderTargets(d10_context(i),count,count?&v:NULL,as11_DepthStencilView(dsv));
}
static void WINAPI d10_OMSetDepthStencilState(ID3D10Device *i,ID3D10DepthStencilState *s,UINT ref)
{ d3d_context_OMSetDepthStencilState(d10_context(i),as11_DepthStencilState(s),ref); }
static void WINAPI d10_OMSetBlendState(ID3D10Device *i,ID3D10BlendState *s,const FLOAT factor[4],UINT mask)
{ d3d_context_OMSetBlendState(d10_context(i),as11_BlendState(s),factor,mask); }
static void WINAPI d10_RSSetState(ID3D10Device *i,ID3D10RasterizerState *s)
{ d3d_context_RSSetState(d10_context(i),as11_RasterizerState(s)); }
static void WINAPI d10_RSSetViewports(ID3D10Device *i,UINT count,const D3D10_VIEWPORT *v)
{
    if (count!=1 || !v) return;
    D3D11_VIEWPORT viewport={(FLOAT)v->TopLeftX,(FLOAT)v->TopLeftY,(FLOAT)v->Width,(FLOAT)v->Height,v->MinDepth,v->MaxDepth};
    d3d_context_RSSetViewports(d10_context(i),count,&viewport);
}
static void WINAPI d10_RSSetScissorRects(ID3D10Device *i,UINT count,const D3D10_RECT *rects)
{ d3d_context_RSSetScissorRects(d10_context(i),count,rects); }
static void WINAPI d10_ClearRenderTargetView(ID3D10Device *i,ID3D10RenderTargetView *v,const FLOAT color[4])
{ d3d_context_ClearRenderTargetView(d10_context(i),as11_RenderTargetView(v),color); }
static void WINAPI d10_ClearDepthStencilView(ID3D10Device *i,ID3D10DepthStencilView *v,UINT flags,FLOAT depth,UINT8 stencil)
{ d3d_context_ClearDepthStencilView(d10_context(i),as11_DepthStencilView(v),flags,depth,stencil); }
static void WINAPI d10_Draw(ID3D10Device *i,UINT count,UINT start)
{ d3d_context_Draw(d10_context(i),count,start); }
static void WINAPI d10_DrawIndexed(ID3D10Device *i,UINT count,UINT start,INT base)
{ d3d_context_DrawIndexed(d10_context(i),count,start,base); }
static void WINAPI d10_ClearState(ID3D10Device *i) { d3d_context_ClearState(d10_context(i)); }
static void WINAPI d10_Flush(ID3D10Device *i) { d3d_context_Flush(d10_context(i)); }
static void WINAPI d10_CopyResource(ID3D10Device *i,ID3D10Resource *dst,ID3D10Resource *src)
{ d3d_context_CopyResource(d10_context(i),as11_resource(dst),as11_resource(src)); }
static void WINAPI d10_CopySubresourceRegion(ID3D10Device *i,ID3D10Resource *dst,UINT di,UINT x,UINT y,UINT z,
        ID3D10Resource *src,UINT si,const D3D10_BOX *box)
{ d3d_context_CopySubresourceRegion(d10_context(i),as11_resource(dst),di,x,y,z,as11_resource(src),si,(const D3D11_BOX *)box); }
static void WINAPI d10_UpdateSubresource(ID3D10Device *i,ID3D10Resource *dst,UINT di,const D3D10_BOX *box,
        const void *data,UINT row,UINT depth)
{ d3d_context_UpdateSubresource(d10_context(i),as11_resource(dst),di,(const D3D11_BOX *)box,data,row,depth); }
