static void check_d3d9_state(IDirect3DDevice9 *dev)
{
    DWORD value;
    D3DMATRIX matrix;
    D3DMATERIAL9 input={.Diffuse={.r=0.25f,.a=1.0f},.Power=7.0f},output;
    if (FAILED(IDirect3DDevice9_GetTextureStageState(dev,0,D3DTSS_COLOROP,&value)) || value!=D3DTOP_MODULATE ||
        FAILED(IDirect3DDevice9_GetTextureStageState(dev,2,D3DTSS_COLOROP,&value)) || value!=D3DTOP_DISABLE ||
        FAILED(IDirect3DDevice9_GetTextureStageState(dev,6,D3DTSS_TEXCOORDINDEX,&value)) || value!=6 ||
        FAILED(IDirect3DDevice9_GetTransform(dev,D3DTS_TEXTURE1,&matrix)) || matrix._11!=1 || matrix._42!=0 ||
        FAILED(IDirect3DDevice9_GetSamplerState(dev,0,D3DSAMP_MAGFILTER,&value)) || value!=D3DTEXF_POINT ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_ZFUNC,&value)) || value!=D3DCMP_LESSEQUAL ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_CULLMODE,&value)) || value!=D3DCULL_CCW)
        ExitProcess(960);
    if (FAILED(IDirect3DDevice9_SetSamplerState(dev,D3DVERTEXTEXTURESAMPLER0,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR)) ||
        FAILED(IDirect3DDevice9_GetSamplerState(dev,D3DVERTEXTEXTURESAMPLER0,D3DSAMP_MAGFILTER,&value)) ||
        value!=D3DTEXF_LINEAR || FAILED(IDirect3DDevice9_GetSamplerState(dev,0,D3DSAMP_MAGFILTER,&value)) ||
        value!=D3DTEXF_POINT || SUCCEEDED(IDirect3DDevice9_GetSamplerState(dev,40,D3DSAMP_MAGFILTER,&value)) ||
        FAILED(IDirect3DDevice9_SetTextureStageState(dev,0,D3DTSS_COLOROP,D3DTOP_MODULATE2X)) ||
        FAILED(IDirect3DDevice9_GetTextureStageState(dev,0,D3DTSS_COLOROP,&value)) || value!=D3DTOP_MODULATE2X ||
        FAILED(IDirect3DDevice9_SetMaterial(dev,&input)) || FAILED(IDirect3DDevice9_GetMaterial(dev,&output)) ||
        output.Power!=7.0f || output.Diffuse.r!=0.25f ||
        FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_CW)) ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_CULLMODE,&value)) || value!=D3DCULL_CW)
        ExitProcess(961);
}

static void check_d3d9_blocks(IDirect3DDevice9 *dev)
{
    D3DLIGHT9 light={.Type=D3DLIGHT_POINT,.Attenuation0=-1};
    BOOL enabled;
    IDirect3DStateBlock9 *lights;
    if (IDirect3DDevice9_SetLight(dev,37,&light)!=D3DERR_INVALIDCALL ||
        IDirect3DDevice9_GetLight(dev,37,&light)!=D3DERR_INVALIDCALL ||
        FAILED(IDirect3DDevice9_LightEnable(dev,37,TRUE)) ||
        FAILED(IDirect3DDevice9_GetLight(dev,37,&light)) || light.Type!=D3DLIGHT_DIRECTIONAL ||
        light.Direction.z!=1.f || light.Diffuse.r!=1.f ||
        FAILED(IDirect3DDevice9_GetLightEnable(dev,37,&enabled)) || enabled!=128 ||
        FAILED(IDirect3DDevice9_BeginStateBlock(dev)) ||
        FAILED(IDirect3DDevice9_LightEnable(dev,37,FALSE)) ||
        FAILED(IDirect3DDevice9_EndStateBlock(dev,&lights))) ExitProcess(975);
    light.Diffuse.r=0.25f;
    if (FAILED(IDirect3DDevice9_SetLight(dev,37,&light)) ||
        FAILED(IDirect3DStateBlock9_Apply(lights)) ||
        FAILED(IDirect3DDevice9_GetLightEnable(dev,37,&enabled)) || enabled ||
        FAILED(IDirect3DDevice9_GetLight(dev,37,&light)) || light.Diffuse.r!=0.25f ||
        IDirect3DStateBlock9_Release(lights)) ExitProcess(976);
    IDirect3DStateBlock9 *all,*pixel,*vertex,*recorded;
    IDirect3DDevice9 *owner;
    IDirect3DVertexBuffer9 *vb,*stream;
    DWORD value;
    UINT offset,stride;
    if (FAILED(IDirect3DDevice9_CreateStateBlock(dev,D3DSBT_ALL,&all)) ||
        FAILED(IDirect3DStateBlock9_GetDevice(all,&owner)) || owner!=dev ||
        FAILED(IDirect3DDevice9_CreateStateBlock(dev,D3DSBT_PIXELSTATE,&pixel)) ||
        FAILED(IDirect3DDevice9_CreateStateBlock(dev,D3DSBT_VERTEXSTATE,&vertex))) ExitProcess(962);
    IDirect3DDevice9_Release(owner);
    if (FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_ZWRITEENABLE,FALSE)) ||
        FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_NONE)) ||
        FAILED(IDirect3DStateBlock9_Apply(pixel)) ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_ZWRITEENABLE,&value)) || !value ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_CULLMODE,&value)) || value!=D3DCULL_NONE ||
        FAILED(IDirect3DStateBlock9_Apply(vertex)) ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_CULLMODE,&value)) || value!=D3DCULL_CW)
        ExitProcess(963);
    IDirect3DStateBlock9_Release(pixel);
    IDirect3DStateBlock9_Release(vertex);
    if (FAILED(IDirect3DDevice9_CreateVertexBuffer(dev,128,0,0,D3DPOOL_MANAGED,&vb,NULL)) ||
        FAILED(IDirect3DDevice9_BeginStateBlock(dev)) ||
        IDirect3DDevice9_BeginStateBlock(dev)!=D3DERR_INVALIDCALL ||
        IDirect3DStateBlock9_Capture(all)!=D3DERR_INVALIDCALL ||
        FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_ZWRITEENABLE,FALSE)) ||
        FAILED(IDirect3DDevice9_SetStreamSource(dev,0,vb,4,32)) ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_ZWRITEENABLE,&value)) || !value ||
        FAILED(IDirect3DDevice9_EndStateBlock(dev,&recorded))) ExitProcess(964);
    IDirect3DVertexBuffer9_Release(vb);
    if (FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_CULLMODE,D3DCULL_CCW)) ||
        FAILED(IDirect3DStateBlock9_Apply(recorded)) ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_ZWRITEENABLE,&value)) || value ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_CULLMODE,&value)) || value!=D3DCULL_CCW ||
        FAILED(IDirect3DDevice9_GetStreamSource(dev,0,&stream,&offset,&stride)) ||
        stream!=vb || offset!=4 || stride!=32) ExitProcess(965);
    IDirect3DVertexBuffer9_Release(stream);
    if (FAILED(IDirect3DStateBlock9_Apply(all)) || FAILED(IDirect3DStateBlock9_Capture(recorded)) ||
        FAILED(IDirect3DDevice9_SetRenderState(dev,D3DRS_ZWRITEENABLE,FALSE)) ||
        FAILED(IDirect3DStateBlock9_Apply(recorded)) ||
        FAILED(IDirect3DDevice9_GetRenderState(dev,D3DRS_ZWRITEENABLE,&value)) || !value ||
        FAILED(IDirect3DDevice9_GetStreamSource(dev,0,&stream,&offset,&stride)) || stream ||
        IDirect3DStateBlock9_Release(recorded) || IDirect3DStateBlock9_Release(all)) ExitProcess(966);
}
