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

/* Like Wine wined3d/stateblock.c, keep the D3D light number independent
 * of the physical light selected by the fixed-function vertex pipeline. */
static struct fixed_light *lookup_light(struct fixed_state *state,DWORD index,BOOL create)
{
    struct fixed_light *free_slot=NULL;
    for (UINT i=0;i<ARRAYSIZE(state->lights);++i) {
        struct fixed_light *l=state->lights+i;
        if (l->defined && l->index==index) return l;
        if (!l->defined && !free_slot) free_slot=l;
    }
    if (!create || !free_slot) return NULL;
    free_slot->index=index;
    free_slot->defined=TRUE;
    free_slot->value=WINED3D_default_light;
    return free_slot;
}
static struct fixed_light *update_light(struct fixture_device *dev,DWORD index,BYTE mask)
{
    struct fixture_block *b=dev->recording;
    struct fixed_light *l=lookup_light(b ? &b->state : &dev->state,index,TRUE);
    if (b && l) b->lights[l-b->state.lights]|=mask;
    return l;
}
static HRESULT WINAPI device_SetLight(IDirect3DDevice9 *iface,DWORD index,const D3DLIGHT9 *value)
{
    if (!value) return D3DERR_INVALIDCALL;
    switch (value->Type) {
    case D3DLIGHT_POINT: case D3DLIGHT_SPOT:
        if (value->Attenuation0<0.f || value->Attenuation1<0.f || value->Attenuation2<0.f)
            return D3DERR_INVALIDCALL;
        break;
    case D3DLIGHT_DIRECTIONAL: break;
    default: return D3DERR_INVALIDCALL;
    }
    struct fixed_light *l=update_light(device_impl(iface),index,1);
    if (!l) return D3DERR_OUTOFVIDEOMEMORY;
    l->value=*value;
    return D3D_OK;
}
static HRESULT WINAPI device_LightEnable(IDirect3DDevice9 *iface,DWORD index,BOOL enabled)
{
    struct fixed_light *l=update_light(device_impl(iface),index,2);
    if (!l) return D3DERR_OUTOFVIDEOMEMORY;
    l->enabled=!!enabled;
    return D3D_OK;
}
static HRESULT WINAPI device_GetLight(IDirect3DDevice9 *iface,DWORD index,D3DLIGHT9 *value)
{
    struct fixed_light *l=lookup_light(&device_impl(iface)->state,index,FALSE);
    if (!l || !value) return D3DERR_INVALIDCALL;
    *value=l->value;
    return D3D_OK;
}
static HRESULT WINAPI device_GetLightEnable(IDirect3DDevice9 *iface,DWORD index,BOOL *enabled)
{
    struct fixed_light *l=lookup_light(&device_impl(iface)->state,index,FALSE);
    if (!l || !enabled) return D3DERR_INVALIDCALL;
    *enabled=l->enabled ? 128 : 0;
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
