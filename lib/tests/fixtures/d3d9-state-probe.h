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
