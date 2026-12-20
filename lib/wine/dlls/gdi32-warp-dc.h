/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine win32u/dib.c's memory-backed DIB, using the compact guest DC and
 * bitmap objects. Only formats with an equivalent compact raster layout
 * are accepted. The caller owns the pixels for the lifetime of the DC. */
struct warp_create_memory_dc {
    void *memory;
    UINT format,width,height,pitch;
    HDC device_dc;
    const PALETTEENTRY *colors;
    HDC dc;
    HBITMAP bitmap;
};
struct warp_destroy_memory_dc {
    HDC dc;
    HBITMAP bitmap;
};
_Static_assert(sizeof(struct warp_create_memory_dc)==56,"AMD64 D3DKMT_CREATEDCFROMMEMORY");
_Static_assert(sizeof(struct warp_destroy_memory_dc)==16,"AMD64 D3DKMT_DESTROYDCFROMMEMORY");

static LONG create_warp_memory_dc(struct warp_create_memory_dc *desc)
{
    enum { D3DDDIFMT_A8R8G8B8=21, D3DDDIFMT_X8R8G8B8=22 };
    const LONG invalid=(LONG)0xc000000d, unsupported=(LONG)0xc00000bb;
    if (!kmt_accessible(desc,sizeof(*desc),TRUE)) return invalid;
    const struct warp_create_memory_dc input=*desc;
    if (!input.memory || !input.device_dc || !input.width || !input.height) return invalid;
    if (input.format!=D3DDDIFMT_A8R8G8B8 && input.format!=D3DDDIFMT_X8R8G8B8)
        return unsupported;
    if (input.width>INT_MAX/4 || input.height>INT_MAX || input.pitch>INT_MAX ||
        input.pitch<input.width*4 || input.height>UINT_MAX/input.pitch ||
        (((ULONG_PTR)input.memory | input.pitch)&3) ||
        !kmt_accessible(input.memory,(SIZE_T)input.height*input.pitch,TRUE)) return invalid;

    HDC dc=CreateCompatibleDC(input.device_dc);
    if (!dc) return invalid;

    struct dib_bitmap *bmp=calloc(1,sizeof(*bmp));
    if (!bmp) goto error;
    bmp->width=input.width;
    bmp->height=-(LONG)input.height;
    bmp->stride=input.pitch;
    bmp->bpp=32;
    bmp->dib_section=TRUE;
    bmp->external_bits=input.memory;
    bmp->memory_dc=dc;

    HBITMAP bitmap=alloc_gdi_handle(&bmp->header,NTGDI_OBJ_BITMAP,NULL);
    if (!bitmap) { free(bmp); goto error; }
    if (!SelectObject(dc,bitmap)) {
        DeleteObject(bitmap);
        goto error;
    }

    desc->dc=dc;
    desc->bitmap=bitmap;
    return 0;

error:
    DeleteDC(dc);
    return invalid;
}

LONG WINAPI D3DKMTCreateDCFromMemory(struct warp_create_memory_dc *desc)
{
    const DWORD error=GetLastError();
    const LONG status=create_warp_memory_dc(desc);
    SetLastError(error);
    return status;
}

LONG WINAPI D3DKMTDestroyDCFromMemory(const struct warp_destroy_memory_dc *desc)
{
    const DWORD error=GetLastError();
    LONG status=(LONG)0xc000000d;
    if (kmt_accessible(desc,sizeof(*desc),FALSE)) {
        const struct warp_destroy_memory_dc request=*desc;
        pthread_mutex_lock(&gdi_lock);
        struct dib_bitmap *bmp=GDI_GetObjPtr(request.bitmap,NTGDI_OBJ_BITMAP);
        if (bmp) {
            const BOOL owned=bmp->memory_dc && bmp->memory_dc==request.dc;
            GDI_ReleaseObj(request.bitmap);
            DC *dc=owned ? get_dc_ptr(request.dc) : NULL;
            if (dc) {
                release_dc_ptr(dc);
                DeleteObject(request.bitmap);
                if (DeleteDC(request.dc)) status=0;
            }
        }
        pthread_mutex_unlock(&gdi_lock);
    }
    SetLastError(error);
    return status;
}
