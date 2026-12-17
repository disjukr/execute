/* SPDX-License-Identifier: MIT */
#include "shader-fixture-code.h"
static void check_draw(ID3D11Device *device,ID3D11DeviceContext *context)
{
    ID3D11VertexShader *vs=NULL;
    ID3D11PixelShader *ps=NULL;
    ID3D11InputLayout *layout=NULL;
    const D3D11_INPUT_ELEMENT_DESC input={"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0};
    if (ID3D11Device_CreateVertexShader(device,vs_a,sizeof(vs_a),NULL,NULL)!=S_FALSE) ExitProcess(81);
    if (FAILED(ID3D11Device_CreateVertexShader(device,vs_a,sizeof(vs_a),NULL,&vs))) ExitProcess(82);
    if (FAILED(ID3D11Device_CreatePixelShader(device,literal_ps,sizeof(literal_ps),NULL,&ps))) ExitProcess(83);
    if (FAILED(ID3D11Device_CreateInputLayout(device,&input,1,vs_a,sizeof(vs_a),&layout))) ExitProcess(84);
    /* The default D3D11 rasterizer culls back faces. Use clockwise winding. */
    const FLOAT points[][4]={{-.95f,.05f,0,1},{-.5f,.95f,0,1},{-.05f,.05f,0,1}};
    const D3D11_BUFFER_DESC desc={sizeof(points),D3D11_USAGE_IMMUTABLE,D3D11_BIND_VERTEX_BUFFER};
    const D3D11_SUBRESOURCE_DATA data={points};
    ID3D11Buffer *vb=NULL;
    if (FAILED(ID3D11Device_CreateBuffer(device,&desc,&data,&vb))) ExitProcess(85);
    ID3D11Texture2D *target=create_target(device,4,3);
    ID3D11RenderTargetView *view=NULL;
    if (FAILED(ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource *)target,NULL,&view))) ExitProcess(86);
    const FLOAT red[]={1,0,0,1};
    ID3D11DeviceContext_ClearRenderTargetView(context,view,red);
    const UINT stride=16,offset=0;
    ID3D11DeviceContext_IASetVertexBuffers(context,0,1,&vb,&stride,&offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(context,D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetInputLayout(context,layout);
    ID3D11DeviceContext_VSSetShader(context,vs,NULL,0);
    ID3D11DeviceContext_PSSetShader(context,ps,NULL,0);
    ID3D11DeviceContext_OMSetRenderTargets(context,1,&view,NULL);
    const D3D11_VIEWPORT viewport={0,0,2,2,0,1};
    ID3D11DeviceContext_RSSetViewports(context,1,&viewport);
    ID3D11DeviceContext_Draw(context,3,0);
    /* A second draw must transform the same triangle without disturbing the first. */
    const D3D11_VIEWPORT shifted={2,1,2,2,.25f,.75f};
    ID3D11DeviceContext_RSSetViewports(context,1,&shifted);
    ID3D11DeviceContext_Draw(context,3,0);
    ID3D11DeviceContext_ClearState(context);
    D3D11_TEXTURE2D_DESC staging_desc;
    ID3D11Texture2D_GetDesc(target,&staging_desc);
    staging_desc.Usage=D3D11_USAGE_STAGING;
    staging_desc.BindFlags=0;
    staging_desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D *staging=NULL;
    if (FAILED(ID3D11Device_CreateTexture2D(device,&staging_desc,NULL,&staging))) ExitProcess(87);
    ID3D11DeviceContext_CopyResource(context,(ID3D11Resource *)staging,(ID3D11Resource *)target);
    D3D11_MAPPED_SUBRESOURCE map;
    if (FAILED(ID3D11DeviceContext_Map(context,(ID3D11Resource *)staging,0,D3D11_MAP_READ,0,&map))) ExitProcess(88);
    for (UINT y=0;y<3;y++) for (UINT x=0;x<4;x++) {
        const BYTE *p=(BYTE *)map.pData+y*map.RowPitch+x*4;
        BOOL drawn=(!x && !y) || (x==2 && y==1);
        if (*(const DWORD *)p!=(drawn ? 0xff004080u : 0xffff0000u)) ExitProcess(89);
    }
    ID3D11DeviceContext_Unmap(context,(ID3D11Resource *)staging,0);
    ID3D11Texture2D_Release(staging);
    ID3D11RenderTargetView_Release(view);
    ID3D11Texture2D_Release(target);
    ID3D11Buffer_Release(vb);
    ID3D11InputLayout_Release(layout);
    ID3D11PixelShader_Release(ps);
    ID3D11VertexShader_Release(vs);
}
