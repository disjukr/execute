/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine DIB gradients and source-over pixels on guest memory and window DCs. */
#define memcpy region_memcpy
#include "wine-gdi-images.inc"
#undef memcpy

static BOOL gradient_mesh(DC *dc,paint_target *target,TRIVERTEX *vertices,ULONG count,
                          const ULONG *mesh,ULONG shapes,ULONG mode)
{
    if (copy_format(target)==COPY_INDEX8) return FALSE;
    const unsigned step=mode==GRADIENT_FILL_TRIANGLE ? 3 : 2;
    POINT *points=malloc((SIZE_T)count*sizeof(*points));
    WINEREGION *clip=NULL;
    BOOL ok=FALSE;
    if (!points) return FALSE;
    if (dc->hClipRgn && !(clip=GDI_GetObjPtr(dc->hClipRgn,NTGDI_OBJ_REGION))) goto done;
    for (ULONG i=0;i<count;i++)
        if (!map_point(dc,(POINT){vertices[i].x,vertices[i].y},&points[i],FALSE)) goto done;

    for (ULONG i=0;i<shapes;i++,mesh+=step) {
        RECT bounds,piece;
        TRIVERTEX v[3];
        if (mode==GRADIENT_FILL_TRIANGLE) {
            GRADIENT_TRIANGLE triangle={mesh[0],mesh[1],mesh[2]};
            if (triangle.Vertex1>=count || triangle.Vertex2>=count || triangle.Vertex3>=count) goto done;
            get_gradient_triangle_vertices(&triangle,vertices,points,v,&bounds);
        } else {
            GRADIENT_RECT rect={mesh[0],mesh[1]};
            if (rect.UpperLeft>=count || rect.LowerRight>=count) goto done;
            if (mode==GRADIENT_FILL_RECT_H) get_gradient_hrect_vertices(&rect,vertices,points,v,&bounds);
            else get_gradient_vrect_vertices(&rect,vertices,points,v,&bounds);
        }
        /* Bound Wine's signed edge products and unsigned COLOR16 interpolation. */
        UINT64 w=(INT64)bounds.right-bounds.left,h=(INT64)bounds.bottom-bounds.top;
        if (mode==GRADIENT_FILL_TRIANGLE ? w*h>INT_MAX/2 :
            (mode==GRADIENT_FILL_RECT_H ? w : h)>UINT_MAX/65535) goto done;
        if (!intersect_rect(&bounds,&bounds,&dc->device_rect) ||
            !intersect_rect(&bounds,&bounds,&dc->attr->vis_rect)) continue;
        if (!target->bitmap) for (unsigned j=0;j<step;j++) {
            COLOR16 red=v[j].Red;
            v[j].Red=v[j].Blue;
            v[j].Blue=red;
            v[j].Alpha=0xffff;
        }
        unsigned index=0;
        while (next_clip_rect(clip,&index,&bounds,&piece))
            if (!gradient_rect_8888(&target->dib,&piece,v,mode)) goto done;
    }
    ok=TRUE;
done:
    if (clip) GDI_ReleaseObj(dc->hClipRgn);
    free(points);
    return ok;
}

BOOL WINAPI GdiGradientFill(HDC hdc,TRIVERTEX *vertices,ULONG count,void *mesh,ULONG shapes,ULONG mode)
{
    if (!vertices || !count || !mesh || !shapes || mode>GRADIENT_FILL_TRIANGLE ||
        count>INT_MAX || shapes>UINT_MAX/3) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    /* As in NtGdiGradientFill, reject a bad index before drawing any shape. */
    ULONG indices=shapes*(mode==GRADIENT_FILL_TRIANGLE ? 3 : 2);
    for (ULONG i=0;i<indices;i++) if (((ULONG *)mesh)[i]>=count) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    paint_target target;
    BOOL ok=FALSE;
    if (get_paint_target(dc,&target)) {
        ok=gradient_mesh(dc,&target,vertices,count,mesh,shapes,mode);
        release_paint_target(&target);
    }
    release_dc_ptr(dc);
    return ok;
}

static BOOL image_transfer(DC *dst,const blit_span *d,const paint_target *target,
                           DC *src,const blit_span *s,const paint_target *source,
                           const BLENDFUNCTION *blend,COLORREF key)
{
    enum copy_format from=copy_format(source),to=copy_format(target);
    if (blend && ((blend->AlphaFormat && from==COPY_INDEX8) || to==COPY_INDEX8)) return FALSE;
    if (s->x<src->device_rect.left || s->y<src->device_rect.top ||
        (INT64)s->x+s->w>src->device_rect.right || (INT64)s->y+s->h>src->device_rect.bottom) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    RECT bounds=copy_visible_rect(&dst->device_rect,d->x,d->y,d->w,d->h),piece;
    if (!intersect_rect(&bounds,&bounds,&dst->attr->vis_rect)) return TRUE;
    RECT area={s->x,s->y,s->x+s->w,s->y+s->h};
    BOOL alias=target->dib.bits.ptr==source->dib.bits.ptr && intersect_rect(&piece,&area,&bounds);
    if (alias && blend) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    WINEREGION *clip=NULL;
    if (dst->hClipRgn && !(clip=GDI_GetObjPtr(dst->hClipRgn,NTGDI_OBJ_REGION))) return FALSE;
    /* Transparent copies may overlap. Capture the input before the first write. */
    DWORD *saved=NULL;
    BOOL ok=FALSE;
    if (alias) {
        saved=malloc((SIZE_T)s->w*s->h*sizeof(*saved));
        if (!saved) goto done;
        for (int j=0;j<s->h;j++)
            for (int i=0;i<s->w;i++)
                saved[(SIZE_T)j*s->w+i]=read_device_pixel(source,s->x+i,s->y+j);
    }
    unsigned index=0;
    while (next_clip_rect(clip,&index,&bounds,&piece)) {
        for (int y=piece.top;y<piece.bottom;y++) {
            int sy=blit_sample(y,d->y,d->h,d->reverse_y,s->y,s->h,s->reverse_y,TRUE,FALSE);
            BYTE *row=copy_scanline(&target->dib,y);
            for (int x=piece.left;x<piece.right;x++) {
                int sx=blit_sample(x,d->x,d->w,d->reverse_x,s->x,s->w,s->reverse_x,TRUE,TRUE);
                DWORD p=saved ? saved[(SIZE_T)(sy-s->y)*s->w+sx-s->x] : read_device_pixel(source,sx,sy);
                COLORREF color=target_pixel_color(source,p);
                if (!blend && color==(key&0xffffff)) continue;
                if (to==COPY_INDEX8) {
                    row[x]=colorref_to_pixel_colortable(&target->dib,color);
                    continue;
                }
                DWORD *pixel=(DWORD *)row+x;
                DWORD value=to==COPY_BGRX ? colorref_to_pixel_888(&target->dib,color) : color;
                value|=from==COPY_INDEX8 ? 0xff000000 : p&0xff000000;
                if (blend) {
                    BYTE a=blend->SourceConstantAlpha;
                    if (!blend->AlphaFormat && !target->bitmap) value=blend_argb_no_src_alpha(*pixel,value,a);
                    else if (!blend->AlphaFormat) value=blend_argb_constant_alpha(*pixel,value,a);
                    else if (a==255) value=blend_argb(*pixel,value);
                    else value=blend_argb_alpha(*pixel,value,a);
                }
                *pixel=target->bitmap || blend ? value : value|0xff000000;
            }
        }
    }
    ok=TRUE;
done:
    if (saved) free(saved);
    if (clip) GDI_ReleaseObj(dst->hClipRgn);
    return ok;
}

static BOOL transfer_dc(HDC dst,int x,int y,int w,int h,HDC src,int sx,int sy,int sw,int sh,
                        const BLENDFUNCTION *blend,COLORREF key)
{
    if (w<0 || h<0 || sw<0 || sh<0 || (blend && (blend->BlendOp!=AC_SRC_OVER ||
        blend->BlendFlags || (blend->AlphaFormat & ~AC_SRC_ALPHA)))) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DC *dd=get_dc_ptr(dst);
    if (!dd) return FALSE;
    DC *sd=get_dc_ptr(src);
    BOOL ok=FALSE;
    blit_span d,s;
    paint_target target,source;
    if (sd && map_blit_span(dd,x,y,w,h,&d) && map_blit_span(sd,sx,sy,sw,sh,&s)) {
        if (!s.w || !s.h || !d.w || !d.h) ok=TRUE;
        else if (get_paint_target(dd,&target)) {
            if (get_paint_target(sd,&source)) {
                ok=image_transfer(dd,&d,&target,sd,&s,&source,blend,key);
                release_paint_target(&source);
            }
            release_paint_target(&target);
        }
    }
    if (sd) release_dc_ptr(sd);
    release_dc_ptr(dd);
    return ok;
}

#ifndef EXECUTE_TEST_COMPACT_GDI_ALPHA
BOOL WINAPI GdiAlphaBlend(HDC dst,int x,int y,int w,int h,HDC src,int sx,int sy,int sw,int sh,BLENDFUNCTION blend)
{
    return transfer_dc(dst,x,y,w,h,src,sx,sy,sw,sh,&blend,0);
}
#endif

BOOL WINAPI GdiTransparentBlt(HDC dst,int x,int y,int w,int h,HDC src,int sx,int sy,int sw,int sh,UINT key)
{
    return transfer_dc(dst,x,y,w,h,src,sx,sy,sw,sh,NULL,key);
}
