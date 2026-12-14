/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Freeze each projected brush during sizing. A solid fill is a single white
 * coverage sample. A nine-grid retains its small tile and four insets. */
static HRESULT prepare_paint(visual *v,unsigned *commands,unsigned *pixels)
{
    struct projected_visual *p=v->projection;
    if (p->paint) { dispose(p->paint); p->paint=NULL; }
    p->paint_count=0;
    if (!p->brush || !p->visible || p->opacity<=0 || p->size.x<=0 || p->size.y<=0 ||
        p->size.x>DCOMP_INLINE_RASTER_MAX_EDGE || p->size.y>DCOMP_INLINE_RASTER_MAX_EDGE) return S_OK;
    struct composition_paint paint={0};
    if (!v->dev->resolve_paint(p->brush,&paint)) return S_OK;
    UINT w=(UINT)(p->size.x+0.5f),h=(UINT)(p->size.y+0.5f),sw=1,sh=1;
    if (!w || !h) return S_OK;
    browser_raster *s=(void *)paint.surface;
    if (s) {
        if (s->vt!=browser_raster_vt || !s->snapshot) return S_OK;
        if (!paint.masked && s->format!=DXGI_FORMAT_A8_UNORM) {
            if (++*commands>DCOMP_MAX_RECORDS) return E_OUTOFMEMORY;
            p->paint=allocate(sizeof(struct layer));
            if (!p->paint) return E_OUTOFMEMORY;
            p->paint_count=1;
            p->paint[0]=(struct layer){s->snapshot,0,0,DCOMP_SOURCE_BROWSER_SNAPSHOT};
            return S_OK;
        }
        if (!s->backing || s->update) return S_OK;
        sw=min(w,s->width);
        sh=min(h,s->height);
    }
    UINT inset[4];
    for (UINT i=0;i<4;i++) {
        if (!(paint.insets[i]>=0 && paint.insets[i]<=DCOMP_INLINE_RASTER_MAX_EDGE)) return E_INVALIDARG;
        inset[i]=(UINT)(paint.insets[i]+0.5f);
    }
    if (inset[0]+inset[2]>=sw || inset[1]+inset[3]>=sh) return S_OK;
    UINT slots=2+(sw*sh+15)/16;
    if (++*commands>DCOMP_MAX_RECORDS || (*pixels+=slots)>DCOMP_MAX_PIXEL_SLOTS) return E_OUTOFMEMORY;
    struct layer *records=allocate(sizeof(*records)*(slots+1));
    if (!records) return E_OUTOFMEMORY;
    records[0]=(struct layer){w,h,0,DCOMP_SOURCE_COVERAGE};
    __builtin_memcpy(records+1,paint.color,16);
    UINT meta[4]={sw,sh,inset[0]|(inset[1]<<16),inset[2]|(inset[3]<<16)};
    __builtin_memcpy(records+2,meta,16);
    BYTE *dst=(BYTE *)(records+3);
    if (!s) *dst=255;
    else {
        HRESULT (WINAPI *copy)(IDXGIDevice *,IDXGISurface *,BYTE *,UINT,UINT)=
            (void *)GetProcAddress(GetModuleHandleW(L"dxgi.dll"),"ExecuteDxgiCopyCoverage");
        HRESULT hr=copy ? copy(s->renderer,s->backing,dst,sw,sh) : E_NOTIMPL;
        if (FAILED(hr)) { dispose(records); return hr; }
    }
    p->paint_count=slots+1;
    p->paint=records;
    return S_OK;
}
static UINT emit_paint(visual *v,struct layer *layers)
{
    struct projected_visual *p=v->projection;
    UINT count=p->paint_count;
    if (!count) return 0;
    for (UINT i=0;i<count;i++) layers[i]=p->paint[i];
    dispose(p->paint);
    p->paint=NULL;
    p->paint_count=0;
    return count;
}
