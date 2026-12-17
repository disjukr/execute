/* The Windows source DIB stores premultiplied BGRA. ImageData accepts
 * straight RGBA, so do not flatten a transparent window against a color. */
static BYTE straight_component(BYTE value,unsigned alpha)
{
    return (BYTE)min(255,(value*255+alpha/2)/alpha);
}

BOOL WINAPI ExecuteLayeredWindowPixels(HDC dest,HDC source,const SIZE *size,const POINT *origin,
                                        const RECT *dirty,COLORREF key,const BLENDFUNCTION *blend,DWORD flags)
{
    if (!size || !origin || !dirty || dest==source) return FALSE;
    DC *dst=get_dc_ptr(dest);
    if (!dst) return FALSE;
    DC *src=get_dc_ptr(source);
    BOOL success=FALSE;
    paint_target target,input;
    if (!src || dst->device_rect.right!=size->cx || dst->device_rect.bottom!=size->cy ||
        !get_paint_target(dst,&target)) goto done;
    if (target.bitmap || !get_paint_target(src,&input)) goto release_target;
    POINT start;
    RECT area;
    BOOL per_pixel=(flags&ULW_ALPHA) && blend && (blend->AlphaFormat&AC_SRC_ALPHA);
    UINT opacity=(flags&ULW_ALPHA) && blend ? blend->SourceConstantAlpha : 255;
    if (!input.bitmap || (input.dib.bit_count!=32 && (per_pixel || input.dib.bit_count!=8)) ||
        !map_point(src,*origin,&start,FALSE)) goto release_input;
    if (intersect_rect(&area,&dst->device_rect,dirty)) {
        if ((INT64)start.x+area.left<0 || (INT64)start.y+area.top<0 ||
            (INT64)start.x+area.right>src->device_rect.right ||
            (INT64)start.y+area.bottom>src->device_rect.bottom) goto release_input;
        for (int y=area.top;y<area.bottom;y++) {
            DWORD *out=(DWORD *)copy_scanline(&target.dib,y);
            for (int x=area.left;x<area.right;x++) {
                DWORD pixel=read_device_pixel(&input,start.x+x,start.y+y);
                unsigned alpha=per_pixel ? pixel>>24 : 255;
                COLORREF color=target_pixel_color(&input,pixel);
                if (!alpha || !opacity || ((flags&ULW_COLORKEY) && color==(key&0xffffff))) {
                    out[x]=0;
                    continue;
                }
                if (alpha!=255)
                    color=RGB(straight_component(GetRValue(color),alpha),
                              straight_component(GetGValue(color),alpha),
                              straight_component(GetBValue(color),alpha));
                out[x]=color|(((alpha*opacity+127)/255)<<24);
            }
        }
    }
    success=TRUE;
release_input:
    release_paint_target(&input);
release_target:
    release_paint_target(&target);
done:
    if (src) release_dc_ptr(src);
    release_dc_ptr(dst);
    return success;
}
