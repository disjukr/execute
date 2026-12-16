/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Shared renderer for the D3D7 and D3D8 frontends. Keep the incompatible
 * generations of the SDK headers in their own translation units. */
#pragma once
struct legacy_swap {
    UINT width,height,format,count,samples,effect;
    HWND window;
    BOOL windowed,depth;
    UINT depth_format,flags,hz,interval;
};
struct legacy_mode { UINT width,height,hz,format; };
IUnknown *legacy_factory(void);
UINT legacy_adapter_count(IUnknown *);
HMONITOR legacy_monitor(IUnknown *,UINT);
HRESULT legacy_mode(IUnknown *,UINT,void *);
UINT legacy_mode_count(IUnknown *,UINT,UINT);
HRESULT legacy_enum_mode(IUnknown *,UINT,UINT,UINT,void *);
HRESULT legacy_caps(IUnknown *,UINT,UINT,void *,UINT);
HRESULT legacy_identifier(IUnknown *,UINT,DWORD,void *,UINT);
HRESULT legacy_device_type(IUnknown *,UINT,UINT,UINT,UINT,BOOL);
HRESULT legacy_device_format(IUnknown *,UINT,UINT,UINT,DWORD,UINT,UINT);
HRESULT legacy_depth_match(IUnknown *,UINT,UINT,UINT,UINT,UINT);
HRESULT legacy_multisample(IUnknown *,UINT,UINT,UINT,BOOL,UINT);
HRESULT legacy_create(IUnknown *,UINT,UINT,HWND,DWORD,struct legacy_swap *,IUnknown **);
HRESULT legacy_reset(IUnknown *,struct legacy_swap *);
HRESULT legacy_test(IUnknown *);
HRESULT legacy_present(IUnknown *,const RECT *,const RECT *,HWND,const RGNDATA *);
struct legacy_lock { INT pitch; void *bits; };
struct legacy_desc { UINT width,height,format,usage,pool,samples; };
HRESULT legacy_back_buffer(IUnknown *,UINT,UINT,IUnknown **);
HRESULT legacy_image_surface(IUnknown *,UINT,UINT,UINT,IUnknown **);
HRESULT legacy_surface_desc(IUnknown *,struct legacy_desc *);
HRESULT legacy_copy_frame(IUnknown *,IUnknown *,IUnknown *);
HRESULT legacy_lock(IUnknown *,struct legacy_lock *,const RECT *,DWORD);
HRESULT legacy_read_frame(IUnknown *,IUnknown **,const RECT *,struct legacy_lock *);
HRESULT legacy_unlock(IUnknown *);
HRESULT legacy_finish(IUnknown *,IUnknown **);
HRESULT legacy_begin(IUnknown *);
HRESULT legacy_end(IUnknown *);
HRESULT legacy_clear(IUnknown *,DWORD,const void *,DWORD,DWORD,float,DWORD);
HRESULT legacy_render_state(IUnknown *,BOOL,DWORD,DWORD *);
HRESULT legacy_stage_state(IUnknown *,BOOL,DWORD,DWORD,DWORD *);
HRESULT legacy_transform(IUnknown *,BOOL,DWORD,void *);
HRESULT legacy_viewport(IUnknown *,BOOL,void *);
HRESULT legacy_material(IUnknown *,BOOL,void *);
HRESULT legacy_light(IUnknown *,BOOL,DWORD,void *);
HRESULT legacy_light_enable(IUnknown *,BOOL,DWORD,BOOL *);
HRESULT legacy_layout(IUnknown *,BOOL,DWORD *);
HRESULT legacy_draw(IUnknown *,UINT,UINT,const void *,UINT);
HRESULT legacy_draw_indexed(IUnknown *,UINT,UINT,UINT,UINT,const void *,UINT,const void *,UINT);
UINT legacy_texture_memory(IUnknown *);
