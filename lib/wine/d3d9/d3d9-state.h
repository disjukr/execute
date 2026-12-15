/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Render states, fixed-function texture stages and programmable samplers
 * have different index spaces in D3D9. */
static UINT sampler_slot(DWORD sampler)
{
    if (sampler<16) return sampler;
    if (sampler>=D3DDMAPSAMPLER && sampler<=D3DVERTEXTEXTURESAMPLER3)
        return 16+(sampler-D3DDMAPSAMPLER);
    return WINED3D_MAX_COMBINED_SAMPLERS;
}
static HRESULT WINAPI device_SetSamplerState(IDirect3DDevice9 *iface,DWORD sampler,D3DSAMPLERSTATETYPE type,DWORD value)
{
    UINT slot=sampler_slot(sampler);
    if (slot>=WINED3D_MAX_COMBINED_SAMPLERS || !type || type>D3DSAMP_DMAPOFFSET) return D3DERR_INVALIDCALL;
    struct fixture_block *b=device_impl(iface)->recording;
    if (b) b->sampler[slot][type]=TRUE;
    (b ? &b->state : &device_impl(iface)->state)->sampler[slot][type]=value;
    return D3D_OK;
}
static HRESULT WINAPI device_GetSamplerState(IDirect3DDevice9 *iface,DWORD sampler,D3DSAMPLERSTATETYPE type,DWORD *value)
{
    UINT slot=sampler_slot(sampler);
    if (!value || slot>=WINED3D_MAX_COMBINED_SAMPLERS || !type || type>D3DSAMP_DMAPOFFSET) return D3DERR_INVALIDCALL;
    *value=device_impl(iface)->state.sampler[slot][type];
    return D3D_OK;
}
static HRESULT WINAPI device_SetTextureStageState(IDirect3DDevice9 *iface,DWORD stage,D3DTEXTURESTAGESTATETYPE type,DWORD value)
{
    if (stage>=8 || !type || type>D3DTSS_CONSTANT) return D3DERR_INVALIDCALL;
    struct fixture_block *b=device_impl(iface)->recording;
    if (b) b->stage[stage][type]=TRUE;
    (b ? &b->state : &device_impl(iface)->state)->stage[stage][type]=value;
    return D3D_OK;
}
static HRESULT WINAPI device_GetTextureStageState(IDirect3DDevice9 *iface,DWORD stage,D3DTEXTURESTAGESTATETYPE type,DWORD *value)
{
    if (!value || stage>=8 || !type || type>D3DTSS_CONSTANT) return D3DERR_INVALIDCALL;
    *value=device_impl(iface)->state.stage[stage][type];
    return D3D_OK;
}
static HRESULT WINAPI device_SetMaterial(IDirect3DDevice9 *iface,const D3DMATERIAL9 *material)
{
    if (!material) return D3DERR_INVALIDCALL;
    struct fixture_block *b=device_impl(iface)->recording;
    if (b) b->material=TRUE;
    (b ? &b->state : &device_impl(iface)->state)->material=*material;
    return D3D_OK;
}
static HRESULT WINAPI device_GetMaterial(IDirect3DDevice9 *iface,D3DMATERIAL9 *material)
{
    if (!material) return D3DERR_INVALIDCALL;
    *material=device_impl(iface)->state.material;
    return D3D_OK;
}

static HRESULT WINAPI device_GetRenderState(IDirect3DDevice9 *iface,D3DRENDERSTATETYPE state,DWORD *value)
{
    if (!value || state>D3DRS_BLENDOPALPHA) return D3DERR_INVALIDCALL;
    struct fixture_device *dev=device_impl(iface);
    HRESULT hr=D3D_OK;
    if (state==D3DRS_COLORWRITEENABLE) hr=color_write(dev,COLOR_WRITE_QUERY,0);
    if (state==D3DRS_SCISSORTESTENABLE) hr=require_scissor(dev);
    if (SUCCEEDED(hr)) *value=dev->state.rs[state];
    return hr;
}

static HRESULT WINAPI device_SetRenderState(IDirect3DDevice9 *iface,D3DRENDERSTATETYPE state,DWORD value)
{
    if (state>D3DRS_BLENDOPALPHA) return D3DERR_INVALIDCALL;
    struct fixture_device *dev=device_impl(iface);
    unsigned int *rs=dev->state.rs;
    if ((state==D3DRS_COLORWRITEENABLE && (value&~COLOR_WRITE_ALL)) ||
        (state==D3DRS_ZENABLE && value>D3DZB_TRUE) ||
        (state==D3DRS_CULLMODE && (value<D3DCULL_NONE || value>D3DCULL_CCW)) ||
        (state==D3DRS_SRCBLEND && (value<D3DBLEND_ZERO || value>D3DBLEND_SRCALPHASAT)) ||
        (state==D3DRS_DESTBLEND && (value<D3DBLEND_ZERO || value>D3DBLEND_INVDESTCOLOR)) ||
        (state==D3DRS_BLENDOP && (value<D3DBLENDOP_ADD || value>D3DBLENDOP_MAX)))
        return D3DERR_INVALIDCALL;
    if (dev->recording) {
        dev->recording->rs[state]=1;
        dev->recording->state.rs[state]=value;
        return D3D_OK;
    }
    HRESULT hr=D3D_OK;
    if (state==D3DRS_ALPHABLENDENABLE || state==D3DRS_SRCBLEND ||
        state==D3DRS_DESTBLEND || state==D3DRS_BLENDOP) {
        DWORD enabled=state==D3DRS_ALPHABLENDENABLE ? value : rs[D3DRS_ALPHABLENDENABLE];
        DWORD src=state==D3DRS_SRCBLEND ? value : rs[D3DRS_SRCBLEND];
        DWORD dst=state==D3DRS_DESTBLEND ? value : rs[D3DRS_DESTBLEND];
        DWORD op=state==D3DRS_BLENDOP ? value : rs[D3DRS_BLENDOP];
        hr=legacy_status(legacy_send(dev->hwnd,(struct legacy_request){
            .command=LEGACY_BLEND,.resource=dev->target,.width=!!enabled,.height=src|(dst<<4)|(op<<8)}));
    } else if (state==D3DRS_COLORWRITEENABLE) hr=color_write(dev,COLOR_WRITE_SET,value);
    else if (state==D3DRS_SCISSORTESTENABLE) return set_scissor(dev,&dev->scissor,value);
    if (SUCCEEDED(hr)) rs[state]=value;
    return hr;
}
