/* Each mip contains independently pitched BC slices, including mips
 * smaller than a single compression block. Keep the exact block bytes
 * observable to callers that copy into a CPU-readable staging volume. */
static ID3D11Texture3D *make_bc_volume(ID3D11Device *device,ID3D11DeviceContext *ctx,DXGI_FORMAT format)
{
    const BOOL srgb=format==DXGI_FORMAT_BC1_UNORM_SRGB || format==DXGI_FORMAT_BC2_UNORM_SRGB ||
        format==DXGI_FORMAT_BC3_UNORM_SRGB;
    const UINT block=format==DXGI_FORMAT_BC1_UNORM || format==DXGI_FORMAT_BC1_UNORM_SRGB ? 8 : 16;
    const UINT row=2*block+1,slice=2*row+2;
    BYTE red[16]={0},blue[16]={0},data[144]={0};
    if (format==DXGI_FORMAT_BC2_UNORM || format==DXGI_FORMAT_BC2_UNORM_SRGB)
        for (UINT i=0;i<8;i++) red[i]=blue[i]=0xff;
    if (format==DXGI_FORMAT_BC3_UNORM || format==DXGI_FORMAT_BC3_UNORM_SRGB) red[0]=blue[0]=0xff;
    /* 4/31 in a 565 endpoint becomes 4/255 in a linear RGBA8 target. */
    red[block-7]=srgb ? 0x20 : 0xf8;
    blue[block-8]=srgb ? 4 : 0x1f;
    for (UINT i=0;i<block;i++) data[row+block+i]=red[i];
    const D3D11_SUBRESOURCE_DATA levels[]={{data,row,slice},{red,block,0},{red,block,0},{blue,block,0}};
    D3D11_TEXTURE3D_DESC d={8,8,2,0,format,D3D11_USAGE_DEFAULT,D3D11_BIND_SHADER_RESOURCE};
    ID3D11Texture3D *texture,*staging;
    UINT support;
    CHECK(ID3D11Device_CheckFormatSupport(device,format,&support)==S_OK &&
        (support&D3D11_FORMAT_SUPPORT_TEXTURE3D) && (support&D3D11_FORMAT_SUPPORT_SHADER_SAMPLE));
    d.Width=7;
    CHECK(ID3D11Device_CreateTexture3D(device,&d,levels,&texture)==E_INVALIDARG && !texture);
    d.Width=8;
    CHECK(ID3D11Device_CreateTexture3D(device,&d,levels,&texture)==S_OK);
    d.Usage=D3D11_USAGE_STAGING;
    d.BindFlags=0;
    d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    CHECK(ID3D11Device_CreateTexture3D(device,&d,NULL,&staging)==S_OK);
    ID3D11Resource *src=(ID3D11Resource *)texture,*dst=(ID3D11Resource *)staging;
    const D3D11_BOX last={4,4,1,8,8,2};
    ID3D11DeviceContext_UpdateSubresource(ctx,src,0,&last,blue,block,0);
    ID3D11DeviceContext_CopyResource(ctx,dst,src);
    ID3D11DeviceContext_CopySubresourceRegion(ctx,dst,0,0,0,0,src,0,&last);
    D3D11_MAPPED_SUBRESOURCE map;
    CHECK(ID3D11DeviceContext_Map(ctx,dst,0,D3D11_MAP_READ,0,&map)==S_OK);
    CHECK(map.RowPitch==block*2 && map.DepthPitch==block*4);
    const BYTE *p=map.pData;
    for (UINT i=0;i<block;i++) CHECK(p[i]==blue[i] && p[3*block+i]==red[i] && p[7*block+i]==blue[i]);
    ID3D11DeviceContext_Unmap(ctx,dst,0);
    for (UINT i=1;i<4;i++) {
        CHECK(ID3D11DeviceContext_Map(ctx,dst,i,D3D11_MAP_READ,0,&map)==S_OK);
        CHECK(map.RowPitch==block && map.DepthPitch==block);
        for (UINT j=0;j<block;j++) CHECK(((BYTE *)map.pData)[j]==(i==3 ? blue : red)[j]);
        ID3D11DeviceContext_Unmap(ctx,dst,i);
    }
    CHECK(!ID3D11Texture3D_Release(staging));
    return texture;
}

/* Padded UNORM pairs and half floats must keep their storage precision,
 * even for channels that a normalized render target clamps on sampling. */
static ID3D11Texture3D *make_wide_volume(ID3D11Device *device,ID3D11DeviceContext *ctx,UINT index)
{
    static const struct { DXGI_FORMAT format; UINT size; WORD input[2][4]; } cases[]={
        {DXGI_FORMAT_R8G8_UNORM,2,{{0x8d25},{0x51e4}}},
        {DXGI_FORMAT_R16_FLOAT,2,{{0x3800},{0x4000}}},
        {DXGI_FORMAT_R16G16_FLOAT,4,{{0x3c00,0x3400},{0xbc00,0x3c00}}},
        {DXGI_FORMAT_R16G16B16A16_FLOAT,8,{{0x3c00,0x3800,0x3400,0x3c00},{0xbc00,0x3800,0x4000,0x3800}}},
        {DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,4,{{0x4080,0x8000},{0x1000,0xff20}}},
        {DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,4,{{0x4080,0x8000},{0x1000,0xff20}}}
    };
    const UINT size=cases[index].size,row=2*size+1,slice=2*row+3;
    D3D11_TEXTURE3D_DESC d={2,2,2,1,cases[index].format,D3D11_USAGE_DEFAULT,D3D11_BIND_SHADER_RESOURCE};
    const BOOL srgb=d.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || d.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    UINT support;
    CHECK(ID3D11Device_CheckFormatSupport(device,d.Format,&support)==S_OK &&
          (support&D3D11_FORMAT_SUPPORT_TEXTURE3D) && (support&D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) &&
          !!(support&D3D11_FORMAT_SUPPORT_RENDER_TARGET)==!srgb);
    ID3D11Texture3D *texture,*staging;
    D3D11_TEXTURE3D_DESC target=d;
    target.BindFlags|=D3D11_BIND_RENDER_TARGET;
    CHECK(ID3D11Device_CreateTexture3D(device,&target,NULL,NULL)==(srgb ? DXGI_ERROR_UNSUPPORTED : S_FALSE));
    if (size==8) {
        D3D11_TEXTURE3D_DESC large=d;
        large.Width=large.Height=large.Depth=256;
        CHECK(ID3D11Device_CreateTexture3D(device,&large,NULL,&texture)==DXGI_ERROR_UNSUPPORTED && !texture);
    }
    BYTE bytes[80]={0};
    for (UINT z=0;z<2;z++) for (UINT i=0;i<size;i++)
        bytes[z*slice+row+size+i]=((const BYTE *)cases[index].input[z])[i];
    D3D11_SUBRESOURCE_DATA data={bytes,2*size-1,slice};
    CHECK(ID3D11Device_CreateTexture3D(device,&d,&data,&texture)==E_INVALIDARG && !texture);
    data.SysMemPitch=row;
    CHECK(ID3D11Device_CreateTexture3D(device,&d,&data,&texture)==S_OK);
    d.Usage=D3D11_USAGE_STAGING;
    d.BindFlags=0;
    d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    CHECK(ID3D11Device_CreateTexture3D(device,&d,NULL,&staging)==S_OK);
    ID3D11Resource *dst=(ID3D11Resource *)staging;
    ID3D11DeviceContext_CopyResource(ctx,dst,(ID3D11Resource *)texture);
    D3D11_MAPPED_SUBRESOURCE map;
    CHECK(ID3D11DeviceContext_Map(ctx,dst,0,D3D11_MAP_READ,0,&map)==S_OK);
    CHECK(map.RowPitch==2*size && map.DepthPitch==4*size);
    for (UINT z=0;z<2;z++) for (UINT y=0;y<2;y++) for (UINT i=0;i<2*size;i++)
        CHECK(((BYTE *)map.pData)[z*map.DepthPitch+y*map.RowPitch+i]==bytes[z*slice+y*row+i]);
    ID3D11DeviceContext_Unmap(ctx,dst,0);
    if (!srgb) {
        ID3D11Texture3D *output;
        ID3D11RenderTargetView *view;
        CHECK(ID3D11Device_CreateTexture3D(device,&target,NULL,&output)==S_OK);
        CHECK(ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource *)output,NULL,&view)==S_OK);
        const FLOAT clear[]={2,-1,0.5,1};
        const WORD expected[]={0x4000,0xbc00,0x3800,0x3c00};
        ID3D11DeviceContext_ClearRenderTargetView(ctx,view,clear);
        ID3D11RenderTargetView_Release(view);
        ID3D11DeviceContext_CopyResource(ctx,dst,(ID3D11Resource *)output);
        CHECK(!ID3D11Texture3D_Release(output));
        CHECK(ID3D11DeviceContext_Map(ctx,dst,0,D3D11_MAP_READ,0,&map)==S_OK);
        for (UINT i=0;i<4*size;i++)
            CHECK(((WORD *)map.pData)[i]==(d.Format==DXGI_FORMAT_R8G8_UNORM ? 0x00ff : expected[i%(size/2)]));
        ID3D11DeviceContext_Unmap(ctx,dst,0);
    }
    CHECK(!ID3D11Texture3D_Release(staging));
    return texture;
}

/* Update the DXBC and SHDR lengths when replacing the sample instruction. */
static void draw_volume_pixels(ID3D11Device *device,ID3D11DeviceContext *ctx,
        ID3D11Texture2D *rt,ID3D11Texture2D *stage,UINT *code,UINT n,UINT left,UINT right,UINT error)
{
    ID3D11PixelShader *ps;
    D3D11_MAPPED_SUBRESOURCE mapping;
    code[6]=n*sizeof(UINT);
    code[38]=(n-39)*sizeof(UINT);
    code[40]=n-39;
    CHECK(ID3D11Device_CreatePixelShader(device,code,code[6],NULL,&ps)==S_OK);
    ID3D11DeviceContext_PSSetShader(ctx,ps,NULL,0);
    ID3D11PixelShader_Release(ps);
    ID3D11DeviceContext_Draw(ctx,3,0);
    ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource *)stage,(ID3D11Resource *)rt);
    CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)stage,0,D3D11_MAP_READ,0,&mapping)==S_OK);
    const UINT *pixels=mapping.pData;
    if (pixels[0]!=left || pixels[1]!=right) ExitProcess(error);
    ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)stage,0);
}

/* Keep the current sampler and pixel shader. Only the output changes.
 * Mip 1 is 2x1x4. Clear all its slices, clear the tail, then draw to the
 * first slice of the tail. Neither clear may touch the base mip. */
static void check_volume_target(ID3D11Device *device,ID3D11DeviceContext *ctx,UINT left,UINT right)
{
    ID3D11RenderTargetView *old,*view,*bound;
    ID3D11DeviceContext_OMGetRenderTargets(ctx,1,&old,NULL);
    CHECK(old);
    D3D11_TEXTURE3D_DESC d={4,2,8,3,DXGI_FORMAT_R8G8B8A8_UNORM,
        D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE};
    ID3D11Texture3D *out,*stage;
    CHECK(ID3D11Device_CreateTexture3D(device,&d,NULL,&out)==S_OK);
    ID3D11Resource *res=(ID3D11Resource *)out,*actual;
    CHECK(ID3D11Device_CreateRenderTargetView(device,res,NULL,NULL)==S_FALSE);
    CHECK(ID3D11Device_CreateRenderTargetView(device,res,NULL,&view)==S_OK);
    D3D11_RENDER_TARGET_VIEW_DESC desc;
    ID3D11RenderTargetView_GetDesc(view,&desc);
    CHECK(desc.Format==d.Format && desc.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE3D &&
          !desc.Texture3D.MipSlice && !desc.Texture3D.FirstWSlice && desc.Texture3D.WSize==8);
    ID3D11RenderTargetView_GetResource(view,&actual);
    CHECK(actual==res);
    ID3D11Resource_Release(actual);
    const FLOAT red[]={1,0,0,1},black[]={0,0,0,1},green[]={0,1,0,1};
    ID3D11DeviceContext_ClearRenderTargetView(ctx,view,red);
    ID3D11RenderTargetView_Release(view);

    desc.Format=DXGI_FORMAT_UNKNOWN;
    const D3D11_TEX3D_RTV invalid[]={{3,0,1},{32,0,1},{1,4,1},{1,1,4},{1,1,0},{1,UINT_MAX,2}};
    for (UINT i=0;i<ARRAYSIZE(invalid);i++) {
        desc.Texture3D=invalid[i];
        CHECK(ID3D11Device_CreateRenderTargetView(device,res,&desc,&view)==E_INVALIDARG && !view);
    }
    desc.Texture3D=(D3D11_TEX3D_RTV){1,0,UINT_MAX};
    CHECK(ID3D11Device_CreateRenderTargetView(device,res,&desc,&view)==S_OK);
    ID3D11DeviceContext_ClearRenderTargetView(ctx,view,black);
    ID3D11RenderTargetView_Release(view);
    desc.Texture3D.FirstWSlice=1;
    CHECK(ID3D11Device_CreateRenderTargetView(device,res,&desc,&view)==S_OK);
    ID3D11RenderTargetView_GetDesc(view,&desc);
    CHECK(desc.Format==d.Format && desc.Texture3D.MipSlice==1 &&
          desc.Texture3D.FirstWSlice==1 && desc.Texture3D.WSize==3);
    ID3D11DeviceContext_ClearRenderTargetView(ctx,view,green);
    ID3D11DeviceContext_OMSetRenderTargets(ctx,1,&view,NULL);
    ID3D11RenderTargetView_Release(view);
    ID3D11DeviceContext_OMGetRenderTargets(ctx,1,&bound,NULL);
    CHECK(bound==view);
    ID3D11RenderTargetView_Release(bound);
    ID3D11DeviceContext_Draw(ctx,3,0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx,1,&old,NULL);
    ID3D11RenderTargetView_Release(old);

    d.Usage=D3D11_USAGE_STAGING;
    d.BindFlags=0;
    d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    CHECK(ID3D11Device_CreateTexture3D(device,&d,NULL,&stage)==S_OK);
    ID3D11Resource *dest=(ID3D11Resource *)stage;
    CHECK(ID3D11Device_CreateRenderTargetView(device,dest,NULL,&view)==E_INVALIDARG && !view);
    ID3D11DeviceContext_CopyResource(ctx,dest,res);
    CHECK(!ID3D11Texture3D_Release(out));
    for (UINT level=0;level<2;level++) {
        D3D11_MAPPED_SUBRESOURCE mapped;
        CHECK(ID3D11DeviceContext_Map(ctx,dest,level,D3D11_MAP_READ,0,&mapped)==S_OK);
        for (UINT z=0;z<(8u>>level);z++) for (UINT y=0;y<(2u>>level);y++) {
            const UINT *pixels=(const UINT *)((BYTE *)mapped.pData+z*mapped.DepthPitch+y*mapped.RowPitch);
            for (UINT x=0;x<(4u>>level);x++) {
                const UINT expected=!level ? 0xff0000ff : !z ? 0xff000000 :
                    z==1 ? (x ? right : left) : 0xff00ff00;
                if (pixels[x]!=expected) ExitProcess(5400+level*10+z);
            }
        }
        ID3D11DeviceContext_Unmap(ctx,dest,level);
    }
    CHECK(!ID3D11Texture3D_Release(stage));
}

static void check_volume_mips(ID3D11Device *device,ID3D11DeviceContext *ctx)
{
    D3D11_TEXTURE3D_DESC d={8,4,8,4,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_USAGE_DEFAULT,
        D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE,0,D3D11_RESOURCE_MISC_GENERATE_MIPS};
    ID3D11Texture3D *volume,*stage;
    ID3D11ShaderResourceView *view;
    D3D11_MAPPED_SUBRESOURCE mapped;
    D3D11_TEXTURE3D_DESC bad=d;
    bad.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    CHECK(ID3D11Device_CreateTexture3D(device,&bad,NULL,NULL)==E_INVALIDARG);
    bad.BindFlags=D3D11_BIND_RENDER_TARGET;
    CHECK(ID3D11Device_CreateTexture3D(device,&bad,NULL,NULL)==E_INVALIDARG);
    UINT original[256],input[32],blank[4]={0},marker=0xffabcdef;
    for (UINT i=0;i<ARRAYSIZE(original);i++) original[i]=0xff123456;
    for (UINT i=0;i<ARRAYSIZE(input);i++)
        input[i]=0xff000000|(i&1 ? 0xc0 : 0x40)|(i&4 ? 0xc000 : 0x4000)|(i&16 ? 0xe00000 : 0x200000);
    const D3D11_SUBRESOURCE_DATA data[]={{original,32,128},{input,16,32},{blank,8,8},{&marker,4,4}};
    CHECK(ID3D11Device_CreateTexture3D(device,&d,data,&volume)==S_OK);
    ID3D11Resource *res=(ID3D11Resource *)volume;
    d.Usage=D3D11_USAGE_STAGING;
    d.BindFlags=d.MiscFlags=0;
    d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    CHECK(ID3D11Device_CreateTexture3D(device,&d,NULL,&stage)==S_OK);
    ID3D11Resource *dst=(ID3D11Resource *)stage;
    for (UINT pass=0;pass<2;pass++) {
        D3D11_SHADER_RESOURCE_VIEW_DESC srv={.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE3D,
            .Texture3D={1+pass,pass ? UINT_MAX : 2}};
        CHECK(ID3D11Device_CreateShaderResourceView(device,res,&srv,&view)==S_OK);
        ID3D11DeviceContext_GenerateMips(ctx,view);
        ID3D11ShaderResourceView_Release(view);
        ID3D11DeviceContext_CopyResource(ctx,dst,res);
        for (UINT level=0;level<4;level++) {
            CHECK(ID3D11DeviceContext_Map(ctx,dst,level,D3D11_MAP_READ,0,&mapped)==S_OK);
            const UINT *pixels=mapped.pData;
            for (UINT i=0;i<(level==3 ? 1u : 256u>>(level*3));i++) {
                UINT expected=level==0 ? original[i] : level==1 ? input[i] :
                    level==2 ? (i<2 ? 0xff208080 : 0xffe08080) : pass ? 0xff808080 : marker;
                if (pixels[i]!=expected) ExitProcess(5500+10*pass+level);
            }
            ID3D11DeviceContext_Unmap(ctx,dst,level);
        }
    }
    CHECK(!ID3D11Texture3D_Release(stage));
    CHECK(!ID3D11Texture3D_Release(volume));

    /* 1x3x5 -> 1x1x2 -> 1x1x1. The middle row contains 0,4,6,8,12.
     * Linear sampling at output texel centers yields 3 and 9, then 6. */
    d=(D3D11_TEXTURE3D_DESC){1,3,5,0,DXGI_FORMAT_R16_FLOAT,D3D11_USAGE_DEFAULT,
        D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE,0,D3D11_RESOURCE_MISC_GENERATE_MIPS};
    const WORD values[15]={[4]=0x4400,[7]=0x4600,[10]=0x4800,[13]=0x4a00};
    CHECK(ID3D11Device_CreateTexture3D(device,&d,NULL,&volume)==S_OK);
    res=(ID3D11Resource *)volume;
    ID3D11DeviceContext_UpdateSubresource(ctx,res,0,NULL,values,2,6);
    CHECK(ID3D11Device_CreateShaderResourceView(device,res,NULL,&view)==S_OK);
    ID3D11DeviceContext_GenerateMips(ctx,view);
    ID3D11ShaderResourceView_Release(view);
    d.Usage=D3D11_USAGE_STAGING;
    d.BindFlags=d.MiscFlags=0;
    d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    CHECK(ID3D11Device_CreateTexture3D(device,&d,NULL,&stage)==S_OK);
    dst=(ID3D11Resource *)stage;
    ID3D11DeviceContext_CopyResource(ctx,dst,res);
    for (UINT level=1;level<3;level++) {
        CHECK(ID3D11DeviceContext_Map(ctx,dst,level,D3D11_MAP_READ,0,&mapped)==S_OK);
        const WORD *p=mapped.pData;
        CHECK(level==1 ? p[0]==0x4200 && p[1]==0x4880 : p[0]==0x4600);
        ID3D11DeviceContext_Unmap(ctx,dst,level);
    }
    CHECK(!ID3D11Texture3D_Release(stage));
    CHECK(!ID3D11Texture3D_Release(volume));
}

/* VS passes through POSITION and TEXCOORD.xyz. PS reads Texture3D t7
 * with sampler s3, or issues samplerless loads and queries. */
static void check_volume(ID3D11Device *device,ID3D11DeviceContext *ctx)
{
    static const UINT vertex_code[]={
        0x43425844,0,0,0,0,1,0x148,3,
        0x2c,0x80,0xd8,0x4e475349,0x4c,2,8,0x38,
        0,0,3,0,0xf,0x41,0,0,
        3,1,7,0x49534f50,0x4e4f4954,0x58455400,0x524f4f43,0x44,
        0x4e47534f,0x50,2,8,0x38,0,1,3,
        0,0xf,0x44,0,0,3,1,7,
        0x505f5653,0x5449534f,0x4e4f49,0x43584554,0x44524f4f,0,0x52444853,0x68,
        0x10040,0x1a,0x300005f,0x1010f2,0,0x300005f,0x101072,1,
        0x4000067,0x1020f2,0,1,0x3000065,0x102072,1,0x5000036,
        0x1020f2,0,0x101e46,0,0x5000036,0x102072,1,0x101246,
        1,0x100003e,
    };
    static UINT pixel_code[]={
        0x43425844,0,0,0,0,1,0x108,3,
        0x2c,0x60,0x94,0x4e475349,0x2c,1,8,0x20,
        0,0,3,1,7,0x43584554,0x44524f4f,0,
        0x4e47534f,0x2c,1,8,0x20,0,0,3,
        0,0xf,0x545f5653,0x45475241,0x54,0x52444853,0x6c,0x40,
        0x1b,0x300005a,0x106000,3,0x4002858,0x107000,7,0x5555,
        0x3001062,0x101072,1,0x3000065,0x1020f2,0,0xb000048,0x1020f2,
        0,0x101e46,1,0x107e46,7,0x106000,3,0x4001,
        0,0x100003e,
    };
    ID3D11VertexShader *vs;
    ID3D11InputLayout *layout;
    const D3D11_INPUT_ELEMENT_DESC elements[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32B32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0}};
    CHECK(ID3D11Device_CreateInputLayout(device,elements,2,vertex_code,sizeof(vertex_code),&layout)==S_OK);
    CHECK(ID3D11Device_CreateVertexShader(device,vertex_code,sizeof(vertex_code),NULL,&vs)==S_OK);
    ID3D11DeviceContext_VSSetShader(ctx,vs,NULL,0);
    ID3D11DeviceContext_IASetInputLayout(ctx,layout);
    ID3D11VertexShader_Release(vs);
    ID3D11InputLayout_Release(layout);
    static const FLOAT v[][7]={{-1,-1,0,1,.75,.75,0},{-1,3,0,1,.75,.75,0},{3,-1,0,1,.75,.75,2}};
    const D3D11_BUFFER_DESC bd={sizeof(v),D3D11_USAGE_IMMUTABLE,D3D11_BIND_VERTEX_BUFFER};
    const D3D11_SUBRESOURCE_DATA vertices={v};
    ID3D11Buffer *vb;
    const UINT stride=sizeof(v[0]),zero=0;
    CHECK(ID3D11Device_CreateBuffer(device,&bd,&vertices,&vb)==S_OK);
    ID3D11DeviceContext_IASetVertexBuffers(ctx,0,1,&vb,&stride,&zero);
    ID3D11Buffer_Release(vb);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx,D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const D3D11_SAMPLER_DESC samp={.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT,
        .AddressU=D3D11_TEXTURE_ADDRESS_CLAMP,.AddressV=D3D11_TEXTURE_ADDRESS_CLAMP,
        .AddressW=D3D11_TEXTURE_ADDRESS_CLAMP,.ComparisonFunc=D3D11_COMPARISON_NEVER,.MaxLOD=10,.MaxAnisotropy=1};
    ID3D11SamplerState *sampler;
    CHECK(ID3D11Device_CreateSamplerState(device,&samp,&sampler)==S_OK);
    ID3D11DeviceContext_PSSetSamplers(ctx,3,1,&sampler);
    ID3D11SamplerState_Release(sampler);

    D3D11_TEXTURE2D_DESC target={2,1,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},
        D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET};
    ID3D11Texture2D *rt,*stage;
    ID3D11RenderTargetView *rtv;
    CHECK(ID3D11Device_CreateTexture2D(device,&target,NULL,&rt)==S_OK);
    CHECK(ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource *)rt,NULL,&rtv)==S_OK);
    ID3D11DeviceContext_OMSetRenderTargets(ctx,1,&rtv,NULL);
    ID3D11RenderTargetView_Release(rtv);
    const D3D11_VIEWPORT vp={0,0,2,1,0,1};
    ID3D11DeviceContext_RSSetViewports(ctx,1,&vp);
    target.BindFlags=0;
    target.Usage=D3D11_USAGE_STAGING;
    target.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    CHECK(ID3D11Device_CreateTexture2D(device,&target,NULL,&stage)==S_OK);

    /* 12-byte rows and 28-byte slices. Only (1,1,z) is sampled. */
    const UINT base[12]={[4]=0xff112233,[11]=0xff445566},mip=0xff778899,patch=0xffc0ffee;
    D3D11_SUBRESOURCE_DATA data[2]={{base,12,19},{&mip,4,0}};
    D3D11_TEXTURE3D_DESC d={2,2,2,0,DXGI_FORMAT_R8G8B8A8_UNORM,
        D3D11_USAGE_DEFAULT,D3D11_BIND_SHADER_RESOURCE},actual;
    ID3D11Texture3D *texture;
    UINT support;
    CHECK(ID3D11Device_CheckFormatSupport(device,d.Format,&support)==S_OK &&
          (support&D3D11_FORMAT_SUPPORT_TEXTURE3D) && (support&D3D11_FORMAT_SUPPORT_SHADER_LOAD));
    CHECK(ID3D11Device_CreateTexture3D(device,&d,data,&texture)==E_INVALIDARG && !texture);
    data[0].SysMemSlicePitch=28;
    CHECK(ID3D11Device_CreateTexture3D(device,&d,data,NULL)==S_FALSE);
    CHECK(ID3D11Device_CreateTexture3D(device,&d,data,&texture)==S_OK);
    ID3D11Texture3D_GetDesc(texture,&actual);
    CHECK(actual.MipLevels==2 && actual.Depth==2 && actual.Format==d.Format);
    D3D11_RESOURCE_DIMENSION type;
    ID3D11Texture3D_GetType(texture,&type);
    CHECK(type==D3D11_RESOURCE_DIMENSION_TEXTURE3D);
    ID3D11Resource *res;
    CHECK(ID3D11Texture3D_QueryInterface(texture,&IID_IDXGISurface,(void **)&res)==E_NOINTERFACE && !res);
    CHECK(ID3D11Texture3D_QueryInterface(texture,&IID_ID3D11Resource,(void **)&res)==S_OK && res==(ID3D11Resource *)texture);
    ID3D11Resource_Release(res);
    ID3D11Device *owner;
    ID3D11Texture3D_GetDevice(texture,&owner);
    CHECK(owner==device);
    ID3D11Device_Release(owner);

    D3D11_TEXTURE3D_DESC staging=actual;
    staging.Usage=D3D11_USAGE_STAGING;
    staging.CPUAccessFlags=D3D11_CPU_ACCESS_READ|D3D11_CPU_ACCESS_WRITE;
    ID3D11Texture3D *cpu;
    CHECK(ID3D11Device_CreateTexture3D(device,&staging,NULL,&cpu)==E_INVALIDARG && !cpu);
    staging.BindFlags=0;
    CHECK(ID3D11Device_CreateTexture3D(device,&staging,NULL,&cpu)==S_OK);
    ID3D11Resource *dest=(ID3D11Resource *)cpu,*src=(ID3D11Resource *)texture;
    ID3D11DeviceContext_CopyResource(ctx,dest,src);
    D3D11_MAPPED_SUBRESOURCE mapped,again;
    CHECK(ID3D11DeviceContext_Map(ctx,dest,1,D3D11_MAP_READ,0,&mapped)==S_OK);
    CHECK(mapped.RowPitch==4 && mapped.DepthPitch==4 && *(UINT *)mapped.pData==mip);
    CHECK(FAILED(ID3D11DeviceContext_Map(ctx,dest,1,D3D11_MAP_READ,0,&again)));
    ID3D11DeviceContext_Unmap(ctx,dest,1);
    CHECK(ID3D11DeviceContext_Map(ctx,dest,0,D3D11_MAP_READ_WRITE,0,&mapped)==S_OK);
    CHECK(mapped.RowPitch==8 && mapped.DepthPitch==16);
    UINT *pixels3d=mapped.pData;
    CHECK(pixels3d[3]==base[4] && pixels3d[7]==base[11]);
    pixels3d[7]=patch;
    ID3D11DeviceContext_Unmap(ctx,dest,0);
    const D3D11_BOX slice={1,1,1,2,2,2};
    ID3D11DeviceContext_CopySubresourceRegion(ctx,src,0,0,0,1,dest,0,&slice);
    ID3D11DeviceContext_CopySubresourceRegion(ctx,src,0,0,1,0,src,1,NULL);
    ID3D11DeviceContext_CopyResource(ctx,dest,src);
    CHECK(ID3D11DeviceContext_Map(ctx,dest,0,D3D11_MAP_READ,0,&mapped)==S_OK);
    pixels3d=mapped.pData;
    CHECK(pixels3d[2]==mip && pixels3d[3]==base[4] && pixels3d[4]==patch && pixels3d[7]==base[11]);
    ID3D11DeviceContext_Unmap(ctx,dest,0);
    CHECK(!ID3D11Texture3D_Release(cpu));

    /* Relative LOD 0 on a tail view, LOD 1 clamped to a single-level
     * view, and then the full view again all refer to the same texture. */
    const UINT expected[][2]={{base[4],base[11]},{base[4],patch},{mip,mip},
        {mip,mip},{base[4],patch},{mip,mip},{0x51000000,0xac000000},{0xff000051,0xff0000ac},
        {0xff0000ff,0xffff0000},{0xff0000ff,0xffff0000},{0xff0000ff,0xffff0000},
        {0xff000004,0xff040000},{0xff000004,0xff040000},{0xff000004,0xff040000},
        {0xff008d25,0xff0051e4},{0xff000080,0xff0000ff},{0xff0040ff,0xff00ff00},{0xff4080ff,0x80ff8000},
        {0x80000d37,0xff040100},{0x80370d00,0xff000104}};
    const DXGI_FORMAT formats[]={DXGI_FORMAT_BC1_UNORM,DXGI_FORMAT_BC2_UNORM,DXGI_FORMAT_BC3_UNORM,
        DXGI_FORMAT_BC1_UNORM_SRGB,DXGI_FORMAT_BC2_UNORM_SRGB,DXGI_FORMAT_BC3_UNORM_SRGB};
    const UINT wide=8+ARRAYSIZE(formats);
    for (UINT pass=0;pass<ARRAYSIZE(expected);pass++) {
        if (pass==1) {
            const D3D11_BOX r={1,1,1,2,2,2};
            ID3D11DeviceContext_UpdateSubresource(ctx,(ID3D11Resource *)texture,0,&r,&patch,4,0);
        }
        if (pass>=wide) {
            ID3D11Texture3D_Release(texture);
            texture=make_wide_volume(device,ctx,pass-wide);
        } else if (pass>=8) {
            ID3D11Texture3D_Release(texture);
            texture=make_bc_volume(device,ctx,formats[pass-8]);
        } else if (pass>=6) {
            D3D11_MAPPED_SUBRESOURCE mapping;
            ID3D11Texture3D_Release(texture);
            d.Usage=D3D11_USAGE_DYNAMIC;
            d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
            d.Format=pass==6 ? DXGI_FORMAT_A8_UNORM : DXGI_FORMAT_R8_UNORM;
            d.MipLevels=1;
            CHECK(ID3D11Device_CreateTexture3D(device,&d,NULL,&texture)==S_OK);
            res=(ID3D11Resource *)texture;
            CHECK(FAILED(ID3D11DeviceContext_Map(ctx,res,0,D3D11_MAP_READ,0,&mapping)));
            CHECK(ID3D11DeviceContext_Map(ctx,res,0,D3D11_MAP_WRITE_DISCARD,0,&mapping)==S_OK);
            CHECK(mapping.RowPitch>=2 && mapping.DepthPitch>=2*mapping.RowPitch);
            BYTE *bytes=mapping.pData;
            bytes[1+mapping.RowPitch]=0x51;
            bytes[1+mapping.RowPitch+mapping.DepthPitch]=0xac;
            ID3D11DeviceContext_Unmap(ctx,res,0);
            staging.MipLevels=1;
            staging.Format=d.Format;
            staging.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            CHECK(ID3D11Device_CreateTexture3D(device,&staging,NULL,&cpu)==S_OK);
            dest=(ID3D11Resource *)cpu;
            ID3D11DeviceContext_CopyResource(ctx,dest,res);
            CHECK(FAILED(ID3D11DeviceContext_Map(ctx,dest,0,D3D11_MAP_WRITE,0,&mapped)));
            CHECK(ID3D11DeviceContext_Map(ctx,dest,0,D3D11_MAP_READ,0,&mapped)==S_OK);
            CHECK(mapped.RowPitch==2 && mapped.DepthPitch==4 && ((BYTE *)mapped.pData)[3]==0x51 &&
                  ((BYTE *)mapped.pData)[7]==0xac);
            ID3D11DeviceContext_Unmap(ctx,dest,0);
            CHECK(!ID3D11Texture3D_Release(cpu));
        }
        ID3D11ShaderResourceView *view;
        const BOOL partial=pass==3 || pass==4;
        D3D11_SHADER_RESOURCE_VIEW_DESC desc={.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE3D,
            .Texture3D={pass==3 ? 1 : 0,pass==3 ? UINT_MAX : 1}};
        if (pass==3) {
            desc.Texture3D.MipLevels=2;
            CHECK(ID3D11Device_CreateShaderResourceView(device,res,&desc,&view)==E_INVALIDARG && !view);
            desc.Texture3D.MipLevels=UINT_MAX;
        }
        CHECK(ID3D11Device_CreateShaderResourceView(device,(ID3D11Resource *)texture,partial ? &desc : NULL,&view)==S_OK);
        ID3D11ShaderResourceView_GetDesc(view,&desc);
        CHECK(desc.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE3D && desc.Texture3D.MostDetailedMip==(pass==3) &&
              desc.Texture3D.MipLevels==(pass>=8 && pass<wide ? 4 : pass>=6 || partial ? 1 : 2));
        ID3D11ShaderResourceView_GetResource(view,&res);
        CHECK(res==(ID3D11Resource *)texture);
        ID3D11Resource_Release(res);
        ID3D11DeviceContext_PSSetShaderResources(ctx,7,1,&view);
        ID3D11ShaderResourceView_Release(view);
        pixel_code[ARRAYSIZE(pixel_code)-2]=(pass==2 || pass==4 || pass==5) ? 0x3f800000 : 0;
        draw_volume_pixels(device,ctx,rt,stage,pixel_code,ARRAYSIZE(pixel_code),
                expected[pass][0],expected[pass][1],5000+pass);

        if (pass==0) {
            check_volume_target(device,ctx,base[4],base[11]);
            /* The implicit Z gradient spans one texel. A bias of +2 or
             * an explicit gradient of a full slice stack selects mip 1.
             * The signed offsets must instead move within the base mip. */
            const struct { UINT op,offset,value,left,right; } samples[]={
                {74,0,0x40000000,mip,mip},
                {73,0,0x3f800000,mip,mip},
                {73,0,0,base[4],base[11]},
                {69,1|(15<<17),0,base[4],base[4]},
                {72,1|(1<<17),0,base[11],base[11]},
            };
            for (UINT c=0;c<ARRAYSIZE(samples);c++) {
                UINT code[80],n=0;
                for (;n<54;n++) code[n]=pixel_code[n];
                const UINT begin=n++,op=samples[c].op;
                if (samples[c].offset) code[n++]=samples[c].offset;
                for (UINT j=55;j<63;j++) code[n++]=pixel_code[j];
                if (op==73) {
                    code[n++]=0x4002;
                    code[n++]=0;
                    code[n++]=0;
                    code[n++]=samples[c].value;
                    code[n++]=0;
                    code[n++]=0x4001;
                    code[n++]=0;
                } else if (op!=69) {
                    code[n++]=0x4001;
                    code[n++]=samples[c].value;
                }
                code[begin]=(samples[c].offset ? 0x80000000u : 0)|((n-begin)<<24)|op;
                code[n++]=0x0100003e;
                draw_volume_pixels(device,ctx,rt,stage,code,n,samples[c].left,samples[c].right,5300+c);
            }
        }
        if (pass!=0 && pass!=3) continue;
        /* LD and RESINFO use only t7. Exercise the same code with a full
         * resource, a view starting at mip one, and no bound resource. */
        const struct { UINT op, x, y, z, level, color, offset; } cases[]={
            {45,1,1,1,0,pass ? 0 : base[4],1|(15<<17)},
            {45,1,1,0,0,0,1|(15<<17)},
            {45,0,0,0,0,pass ? 0 : base[11],1|(1<<9)|(1<<13)|(1<<17)},
            {45,1,1,1,0,pass ? 0 : base[11]},
            {45,0,0,0,1,pass ? 0 : mip},
            {45,0,0,0,0,pass ? mip : 0},
            {45,1,1,2,0,0},
            {45,1,1,1,UINT_MAX,0},
            {0x83d,0,0,0,0,pass ? 0xffffffff : 0xff808080},
            {61,0,0,0,1,pass ? 0xff000000 : 0xffffffff},
            {61,0,0,0,0,0xffffffff},
            {61,0,0,0,0,0}, /* null SRV */
        };
        for (UINT c=0;c<ARRAYSIZE(cases);c++) {
            if (c+1==ARRAYSIZE(cases)) {
                view=NULL;
                ID3D11DeviceContext_PSSetShaderResources(ctx,7,1,&view);
            }
            /* Copy the signatures and declarations except DCL_SAMPLER. */
            UINT code[ARRAYSIZE(pixel_code)];
            UINT n=0;
            for (;n<41;n++) code[n]=pixel_code[n];
            for (;n<51;n++) code[n]=pixel_code[n+3];
            if (cases[c].offset) {
                code[n++]=0x8b00002d;
                code[n++]=cases[c].offset;
            } else code[n++]=cases[c].op==45 ? 0x0a00002d : 0x07000000|cases[c].op;
            code[n++]=0x1020f2;
            code[n++]=0;
            if (cases[c].op==45) {
                code[n++]=0x4002;
                code[n++]=cases[c].x;
                code[n++]=cases[c].y;
                code[n++]=cases[c].z;
            } else code[n++]=0x4001;
            code[n++]=cases[c].level;
            code[n++]=0x107e46;
            code[n++]=7;
            code[n++]=0x0100003e;
            draw_volume_pixels(device,ctx,rt,stage,code,n,cases[c].color,cases[c].color,5100+pass*20+c);
        }
    }
    ID3D11DeviceContext_ClearState(ctx);
    check_volume_mips(device,ctx);
    CHECK(!ID3D11Texture3D_Release(texture));
    ID3D11Texture2D_Release(rt);
    ID3D11Texture2D_Release(stage);
}
