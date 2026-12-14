/* SPDX-License-Identifier: LGPL-2.1-or-later */
static UINT grid_pixel(UINT i,UINT dest,UINT src,UINT start,UINT end)
{
    if (i<start) return i;
    if (i>=dest-end) return src-(dest-i);
    return start+(i-start)*(src-start-end)/(dest-start-end);
}
static HRESULT pack_effect(struct projected_visual *p,struct composition_program *program,
    UINT width,UINT height,UINT *pixels)
{
    UINT mask_slots=(width*height+3)/4,code_slots=(program->length+15)/16;
    UINT slots=mask_slots+1+code_slots+program->inputs;
    for (UINT i=0;i<program->inputs;i++) {
        browser_raster *s=(void *)program->surfaces[i];
        if (!s) continue;
        if (s->vt!=browser_raster_vt || !s->backing || s->update ||
            s->width>DCOMP_INLINE_RASTER_MAX_EDGE || s->height>DCOMP_INLINE_RASTER_MAX_EDGE) return E_NOTIMPL;
        slots+=(s->width*s->height+3)/4;
    }
    UINT previous=p->paint_count-1;
    if (*pixels-previous+slots>DCOMP_MAX_PIXEL_SLOTS) return E_OUTOFMEMORY;
    struct layer *records=allocate((1+slots)*sizeof(*records));
    if (!records) return E_OUTOFMEMORY;
    records[0]=(struct layer){width,height,0,DCOMP_SOURCE_EFFECT};
    UINT meta[4];
    __builtin_memcpy(meta,p->paint+2,sizeof(meta));
    UINT sw=meta[0],sh=meta[1];
    const BYTE *mask=(const BYTE *)(p->paint+3);
    UINT *output=(UINT *)(records+1);
    for (UINT y=0;y<height;y++) {
        UINT row=sw*grid_pixel(y,height,sh,meta[3]&65535,meta[3]>>16);
        for (UINT x=0;x<width;x++)
            *output++=mask[row+grid_pixel(x,width,sw,meta[2]&65535,meta[2]>>16)]*0x01010101u;
    }
    struct layer *cursor=records+1+mask_slots;
    *cursor++=(struct layer){program->length,program->inputs,0,0};
    for (UINT j=0;j<program->length;j++) ((BYTE *)cursor)[j]=program->data[j];
    cursor+=code_slots;
    HRESULT (WINAPI *copy)(IDXGIDevice *,IDXGISurface *,BYTE *,UINT,UINT)=
        (void *)GetProcAddress(GetModuleHandleW(L"dxgi.dll"),"ExecuteDxgiCopyBgra");
    for (UINT i=0;i<program->inputs;i++) {
        browser_raster *s=(void *)program->surfaces[i];
        if (!s) {
            *cursor++=(struct layer){0,0,0,9};
            continue;
        }
        *cursor++=(struct layer){s->width,s->height,0,DXGI_FORMAT_B8G8R8A8_UNORM};
        HRESULT hr=copy ? copy(s->renderer,s->backing,(BYTE *)cursor,s->width,s->height) : E_NOTIMPL;
        if (FAILED(hr)) { dispose(records); return hr; }
        cursor+=(s->width*s->height+3)/4;
    }
    *pixels=*pixels-previous+slots;
    dispose(p->paint);
    p->paint=records;
    p->paint_count=slots+1;
    return S_OK;
}
