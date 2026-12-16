/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Partial D3DX9 surface provider for the bundled i386 D3D9 device.
 * The native SDK still owns all other paths, including custom surfaces,
 * subrectangles, colour keys, palettes, resampling and invalid inputs. */
#define LOAD_ARGS IDirect3DSurface9 *dst, const PALETTEENTRY *dst_palette, const RECT *dst_rect, \
        const void *src, D3DFORMAT format, UINT pitch, const PALETTEENTRY *src_palette, \
        const RECT *rect, DWORD filter, D3DCOLOR key
#define LOAD_VALUES dst,dst_palette,dst_rect,src,format,pitch,src_palette,rect,filter,key

typedef HRESULT (WINAPI *load_surface_fn)(LOAD_ARGS);

static HRESULT load_sdk_surface(const char *dll, LOAD_ARGS)
{
    UINT bc = format == D3DFMT_DXT1 ? 1 : format == D3DFMT_DXT3 ? 2 : format == D3DFMT_DXT5 ? 3 : 0;
    if (bc && src && rect && !dst_palette && !src_palette && !dst_rect && filter == 1 && !key &&
        dst && dst->lpVtbl == &surface_vtbl) {
        struct fixture_surface *s = surface_impl(dst);
        const D3DSURFACE_DESC *d = &s->desc;
        WORD control;
        __asm__ volatile("fnstcw %0" : "=m"(control));
        if (s->texture && !d->Usage && d->Pool != D3DPOOL_DEFAULT &&
            (d->Format == D3DFMT_A8R8G8B8 || d->Format == D3DFMT_X8R8G8B8) &&
            !rect->left && !rect->top && rect->right == d->Width && rect->bottom == d->Height &&
            pitch == ((d->Width + 3) / 4) * (bc == 1 ? 8 : 16) && (control & 0x0f3f) == 0x003f) {
            D3DLOCKED_RECT lock;
            if (SUCCEEDED(surface_LockRect(dst,&lock,NULL,0))) {
                const UINT request[] = {(UINT)(uintptr_t)src,(UINT)(uintptr_t)lock.pBits,
                    d->Width,d->Height,bc,d->Format == D3DFMT_X8R8G8B8};
                BOOL done = lock.Pitch == 4 * d->Width && GuiRequest(NULL,0xffff0101u,7,request) == 1;
                HRESULT hr = surface_UnlockRect(dst);
                if (done) return hr;
            }
        }
    }
    /* Only eager imports use these entries. The SDK retains its normal
     * module handle and export table for dynamic lookup and fallback. */
    HMODULE module = GetModuleHandleA(dll);
    load_surface_fn load = module ? (load_surface_fn)GetProcAddress(module,"D3DXLoadSurfaceFromMemory") : NULL;
    return load ? load(LOAD_VALUES) : D3DERR_INVALIDCALL;
}

#define SDK_ENTRY(n) \
    HRESULT WINAPI ExecuteLoadDxt##n(LOAD_ARGS) { return load_sdk_surface("d3dx9_" #n ".dll",LOAD_VALUES); }
SDK_ENTRY(24)
SDK_ENTRY(25)
SDK_ENTRY(26)
SDK_ENTRY(27)
SDK_ENTRY(28)
SDK_ENTRY(29)
SDK_ENTRY(30)
SDK_ENTRY(31)
#undef SDK_ENTRY
#undef LOAD_VALUES
#undef LOAD_ARGS
