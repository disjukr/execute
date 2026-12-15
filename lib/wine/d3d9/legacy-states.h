/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Immediate-mode operations shared by the D3D7 and D3D8 devices. */
static HRESULT WINAPI device_BeginScene(legacy_iface *iface)
{ return legacy_begin(device_impl(iface)->backend); }
static HRESULT WINAPI device_EndScene(legacy_iface *iface)
{ return legacy_end(device_impl(iface)->backend); }
static HRESULT WINAPI device_Clear(legacy_iface *iface,DWORD n,READONLY_D3D D3DRECT *rects,
                                   DWORD flags,D3DCOLOR color,float z,DWORD stencil)
{ return legacy_clear(device_impl(iface)->backend,n,rects,flags,color,z,stencil); }
static HRESULT WINAPI device_SetTransform(legacy_iface *iface,D3DTRANSFORMSTATETYPE type,READONLY_D3D D3DMATRIX *m)
{ return legacy_transform(device_impl(iface)->backend,TRUE,transform_index(type),(void *)m); }
static HRESULT WINAPI device_GetTransform(legacy_iface *iface,D3DTRANSFORMSTATETYPE type,D3DMATRIX *m)
{ return legacy_transform(device_impl(iface)->backend,FALSE,transform_index(type),m); }
static HRESULT WINAPI device_SetViewport(legacy_iface *iface,READONLY_D3D legacy_view *v)
{ return legacy_viewport(device_impl(iface)->backend,TRUE,(void *)v); }
static HRESULT WINAPI device_GetViewport(legacy_iface *iface,legacy_view *v)
{ return legacy_viewport(device_impl(iface)->backend,FALSE,v); }
static HRESULT WINAPI device_SetMaterial(legacy_iface *iface,READONLY_D3D legacy_mat *m)
{ return legacy_material(device_impl(iface)->backend,TRUE,(void *)m); }
static HRESULT WINAPI device_GetMaterial(legacy_iface *iface,legacy_mat *m)
{ return legacy_material(device_impl(iface)->backend,FALSE,m); }
static HRESULT WINAPI device_SetLight(legacy_iface *iface,DWORD index,READONLY_D3D legacy_lamp *light)
{ return legacy_light(device_impl(iface)->backend,TRUE,index,(void *)light); }
static HRESULT WINAPI device_GetLight(legacy_iface *iface,DWORD index,legacy_lamp *light)
{ return legacy_light(device_impl(iface)->backend,FALSE,index,light); }
static HRESULT WINAPI device_LightEnable(legacy_iface *iface,DWORD index,BOOL enabled)
{ return legacy_light_enable(device_impl(iface)->backend,TRUE,index,&enabled); }
static HRESULT WINAPI device_GetLightEnable(legacy_iface *iface,DWORD index,BOOL *enabled)
{ return legacy_light_enable(device_impl(iface)->backend,FALSE,index,enabled); }
static HRESULT WINAPI device_SetRenderState(legacy_iface *iface,D3DRENDERSTATETYPE type,DWORD value)
{ return legacy_render_state(device_impl(iface)->backend,TRUE,type,&value); }
static HRESULT WINAPI device_GetRenderState(legacy_iface *iface,D3DRENDERSTATETYPE type,DWORD *value)
{ return legacy_render_state(device_impl(iface)->backend,FALSE,type,value); }
static HRESULT WINAPI device_SetTextureStageState(legacy_iface *iface,DWORD stage,D3DTEXTURESTAGESTATETYPE type,DWORD value)
{ return legacy_stage_state(device_impl(iface)->backend,TRUE,stage,type,&value); }
static HRESULT WINAPI device_GetTextureStageState(legacy_iface *iface,DWORD stage,D3DTEXTURESTAGESTATETYPE type,DWORD *value)
{ return legacy_stage_state(device_impl(iface)->backend,FALSE,stage,type,value); }
