/* Compact window RGBA output. Channel rounding follows
 * Wine's win32u/dibdrv/primitives.c blend_argb, with BGRA to RGBA swizzle.
 * The admitting conditions deliberately exclude other AlphaBlend modes. */

static BOOL alpha_full_rect(const RECT *limit,int x,int y,int width,int height,RECT *out)
{
    INT64 right=(INT64)x+width,bottom=(INT64)y+height;
    if (x<0 || y<0 || x<limit->left || y<limit->top ||
        right>limit->right || bottom>limit->bottom) return FALSE;
    *out=(RECT){x,y,right,bottom};
    return TRUE;
}

static BYTE alpha_over_channel(BYTE premultiplied,BYTE behind,unsigned inverse)
{ return premultiplied+(behind*inverse+127)/255; }

BOOL WINAPI ExecuteBlendImageListIcon(HDC to,int x,int y,int width,int height,
                          HDC from,int sx,int sy,int sw,int sh,BLENDFUNCTION blend)
{
    if (to==from || width<=0 || height<=0 || width!=sw || height!=sh ||
        blend.BlendOp!=AC_SRC_OVER || blend.BlendFlags ||
        blend.SourceConstantAlpha!=255 || blend.AlphaFormat!=AC_SRC_ALPHA) return FALSE;

    DC *dst=get_dc_ptr(to);
    if (!dst) return FALSE;
    DC *src=get_dc_ptr(from);
    BOOL ok=FALSE, got_destination=FALSE, got_source=FALSE;
    paint_target destination,source;
    WINEREGION *clip=NULL;
    HRGN clip_handle=NULL;
    BYTE *snapshot=NULL;
    RECT bounds,source_bounds;

    if (!src || dst->physDev==&dst->nulldrv || src->physDev==&src->nulldrv ||
        !identity_mapping(dst) || !identity_mapping(src)) goto done;
    const browser_device *dd=(const browser_device *)dst->physDev;
    const browser_device *sd=(const browser_device *)src->physDev;
    const DWORD tid=GetCurrentThreadId();
    if (!dd->hwnd || dd->bitmap || dd->tid!=tid || dd->dpi_scale!=1 ||
        sd->hwnd || !sd->bitmap || sd->tid!=tid || sd->dpi_scale!=1 ||
        dst->device_rect.left || dst->device_rect.top || src->device_rect.left || src->device_rect.top ||
        !alpha_full_rect(&dst->device_rect,x,y,width,height,&bounds) ||
        !alpha_full_rect(&src->device_rect,sx,sy,sw,sh,&source_bounds)) goto done;

    got_destination=get_paint_target(dst,&destination);
    if (!got_destination || destination.bitmap ||
        destination.dib.stride!=(INT64)dst->device_rect.right*4) goto done;
    got_source=get_paint_target(src,&source);
    if (!got_source || !source.bitmap || source.dib.bit_count!=32 ||
        source.dib.bits.ptr==destination.dib.bits.ptr) goto done;
    /* Pin the selected bitmap over the whole copy. Confirm its storage is
     * an owned DIB section rather than a compatible or stock bitmap. */
    const struct dib_bitmap *bitmap=GDI_GetObjPtr(source.bitmap,NTGDI_OBJ_BITMAP);
    if (!bitmap) goto done;
    BOOL typed=bitmap->dib_section && bitmap->width==src->device_rect.right &&
        bitmap_height(bitmap)==src->device_rect.bottom && bitmap->bpp==32 &&
        bitmap->stride==(INT64)bitmap->width*4 &&
        source.dib.stride==(bitmap->height<0 ? (INT)bitmap->stride : -(INT)bitmap->stride);
    GDI_ReleaseObj(source.bitmap);
    if (!typed) goto done;
    clip_handle=dst->hClipRgn;
    clip=clip_handle ? GDI_GetObjPtr(clip_handle,NTGDI_OBJ_REGION) : NULL;
    if (clip_handle && !clip) goto done;

    const SIZE_T row_bytes=(SIZE_T)width*4; /* validated within an owned compact device */
    if ((SIZE_T)height>(SIZE_T)-1/row_bytes) goto done;
    snapshot=malloc((SIZE_T)height*row_bytes);
    if (!snapshot) goto done;
    for (int j=0;j<height;++j)
        __movsb(snapshot+(SIZE_T)j*row_bytes,copy_scanline(&source.dib,sy+j)+4*sx,row_bytes);
    /* Callers can retain CreateDIBSection's bits pointer. Validate and
     * subsequently use exactly the captured bytes, not a second reading. */
    for (SIZE_T i=0;i<(SIZE_T)height*row_bytes;i+=4) {
        const BYTE *p=snapshot+i;
        if (p[0]>p[3] || p[1]>p[3] || p[2]>p[3]) goto done;
    }
    if (!intersect_rect(&bounds,&bounds,&dst->attr->vis_rect)) { ok=TRUE; goto done; }

    unsigned index=0;
    RECT piece;
    while (next_clip_rect(clip,&index,&bounds,&piece))
        for (int j=piece.top;j<piece.bottom;++j) {
            const BYTE *row=copy_scanline(&destination.dib,j);
            for (int i=piece.left;i<piece.right;++i)
                if (row[4*i+3]!=255) goto done;
        }

    /* The entire write set was validated before these stores. Window rows
     * are RGBA; the collected DIB rows are premultiplied BGRA. An opaque
     * destination remains opaque for every source pixel. */
    index=0;
    while (next_clip_rect(clip,&index,&bounds,&piece))
        for (int j=piece.top;j<piece.bottom;++j) {
            const BYTE *in=snapshot+(SIZE_T)(j-y)*row_bytes;
            BYTE *out=copy_scanline(&destination.dib,j);
            for (int i=piece.left;i<piece.right;++i) {
                const BYTE *p=in+4*(i-x);
                BYTE *d=out+4*i;
                unsigned inverse=255-p[3];
                d[0]=alpha_over_channel(p[2],d[0],inverse);
                d[1]=alpha_over_channel(p[1],d[1],inverse);
                d[2]=alpha_over_channel(p[0],d[2],inverse);
            }
        }
    ok=TRUE;
done:
    if (snapshot) free(snapshot);
    if (clip) GDI_ReleaseObj(clip_handle);
    if (got_source) release_paint_target(&source);
    if (got_destination) release_paint_target(&destination);
    if (src) release_dc_ptr(src);
    release_dc_ptr(dst);
    return ok;
}

#ifdef EXECUTE_TEST_COMPACT_GDI_ALPHA
BOOL WINAPI GdiAlphaBlend(HDC to,int x,int y,int width,int height,
                          HDC from,int sx,int sy,int sw,int sh,BLENDFUNCTION blend)
{
    return ExecuteBlendImageListIcon(to,x,y,width,height,from,sx,sy,sw,sh,blend);
}
#endif
