/* The accepted AlphaBlend profile is the pinned Wine dibdrv blend_argb
 * equation on caller-authored premultiplied source and A255 destination. */
static uint32_t wine_gdi_blend_opaque(uint32_t src,uint32_t dst)
{
    const unsigned inverse=255-(src>>24);
    uint32_t rgb=0xff000000u;
    for (unsigned shift=0; shift<24; shift+=8) {
        const unsigned s=(src>>shift)&255,d=(dst>>shift)&255;
        rgb|=(s+(d*inverse+127)/255)<<shift;
    }
    return rgb;
}
static int wine_gdi_premultiplied(uint32_t pixel)
{
    const unsigned alpha=pixel>>24;
    return (pixel&255)<=alpha && ((pixel>>8)&255)<=alpha && ((pixel>>16)&255)<=alpha;
}

static int wine_gdi_alpha_blend(uint64_t dst,int32_t dx,int32_t dy,int32_t width,int32_t height,
                                uint64_t src,int32_t sx,int32_t sy,int32_t sw,int32_t sh,
                                uint32_t blend,uint64_t xform)
{
    if (blend!=0x01ff0000u || xform || width!=sw || height!=sh || width<0 || height<0 ||
        sx<0 || sy<0) return 0;
    struct wine_gdi_transfer_view source,target;
    const struct wine_gdi_transfer_rect original={0,0,width,height};
    struct wine_gdi_transfer_rect clip=original;
    int result=0;
    begin_mapping();
    wine_gdi_lock();
    if (!wine_gdi_transfer_view(src,&source) || !wine_gdi_transfer_view(dst,&target) ||
        source.dib==target.dib || source.dib->section || target.dib->section ||
        (int64_t)sx+width>source.width || (int64_t)sy+height>source.height) goto done;
    wine_gdi_transfer_clip(&clip,dx,dy,&target);
    if (clip.x0>=clip.x1 || clip.y0>=clip.y1) { result=1; goto done; }
    /* Check original source, not just the destination-visible subset.
     * Complete protection and format validation before touching destination. */
    if (!wine_gdi_transfer_access(&source,sx,sy,&original,READ) ||
        !wine_gdi_transfer_access(&target,dx,dy,&clip,READ|WRITE)) goto done;
    for (int64_t y=0; y<height; ++y) {
        const uintptr_t in=wine_gdi_transfer_row(&source,sx,sy+y);
        for (int64_t x=0; x<width; ++x) {
            uint32_t pixel;
            guest_read(&pixel,in+(size_t)x*4,4);
            if (!wine_gdi_premultiplied(pixel)) goto done;
        }
    }
    for (int64_t y=clip.y0; y<clip.y1; ++y) {
        const uintptr_t out=wine_gdi_transfer_row(&target,dx+clip.x0,dy+y);
        for (size_t off=0; off<(size_t)(clip.x1-clip.x0)*4; off+=4) {
            uint32_t pixel;
            guest_read(&pixel,out+off,4);
            if (pixel>>24!=255) goto done;
        }
    }
    for (int64_t y=clip.y0; y<clip.y1; ++y) {
        const uintptr_t in=wine_gdi_transfer_row(&source,sx+clip.x0,sy+y);
        const uintptr_t out=wine_gdi_transfer_row(&target,dx+clip.x0,dy+y);
        for (size_t off=0; off<(size_t)(clip.x1-clip.x0)*4; off+=4) {
            uint32_t a,b,blended;
            guest_read(&a,in+off,4);
            guest_read(&b,out+off,4);
            blended=wine_gdi_blend_opaque(a,b);
            guest_write(out+off,&blended,4);
        }
    }
    result=1;
done:
    wine_gdi_unlock();
    end_mapping();
    return result;
}
