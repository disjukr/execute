/* Private full-Wine GDI memory-plane transfers. The owning process/TID is
 * verified before entering; no display surfaces or native handles. */
struct wine_gdi_transfer_view {
    const struct wine_gdi_dib *dib;
    int32_t width,height;
};
struct wine_gdi_transfer_rect { int64_t x0,y0,x1,y1; };

static int wine_gdi_transfer_view(uint64_t handle, struct wine_gdi_transfer_view *view)
{
    const struct wine_gdi_memory_object *dc=wine_gdi_dc(handle);
    if (!dc || dc->state.dc.seed) return 0;
    const struct wine_gdi_memory_object *obj=wine_gdi_dib_object(dc->state.dc.bitmap);
    if (!obj) return 0;
    const struct wine_gdi_dib *dib=&obj->state.dib;
    if (!dib->pixels || dib->deleted || dib->owner!=handle || dib->info.width<=0 ||
        !dib->info.height || dib->info.height==INT32_MIN || dib->info.compression ||
        dib->info.planes!=1 || dib->info.bpp!=32) return 0;
    const int32_t width=dib->info.width,height=dib->info.height<0 ? -dib->info.height : dib->info.height;
    if ((uint64_t)width*4!=dib->stride || (uint64_t)dib->stride*height>dib->mapped) return 0;
    const uintptr_t address=wine_gdi_memory.attrs+(dc-wine_gdi_memory.objects)*sizeof(DC_ATTR);
    DC_ATTR attr;
    if (!guest_can_access(address,sizeof(attr),READ)) return 0;
    guest_read(&attr,address,sizeof(attr));
    if (attr.hdc!=handle || attr.disabled || attr.save_level || attr.graphics_mode!=1 ||
        attr.map_mode!=1 || attr.layout || attr.emf || attr.print ||
        attr.wnd_org.x || attr.wnd_org.y || attr.vport_org.x || attr.vport_org.y ||
        attr.wnd_ext.x!=1 || attr.wnd_ext.y!=1 || attr.vport_ext.x!=1 || attr.vport_ext.y!=1 ||
        attr.vis_rect.left || attr.vis_rect.top || attr.vis_rect.right!=width ||
        attr.vis_rect.bottom!=height) return 0;
    *view=(struct wine_gdi_transfer_view){dib,width,height};
    return 1;
}

static void wine_gdi_transfer_clip(struct wine_gdi_transfer_rect *clip,
                                   int32_t x,int32_t y,const struct wine_gdi_transfer_view *view)
{
    if (clip->x0<-(int64_t)x) clip->x0=-(int64_t)x;
    if (clip->y0<-(int64_t)y) clip->y0=-(int64_t)y;
    if (clip->x1>(int64_t)view->width-x) clip->x1=(int64_t)view->width-x;
    if (clip->y1>(int64_t)view->height-y) clip->y1=(int64_t)view->height-y;
}
static uintptr_t wine_gdi_transfer_row(const struct wine_gdi_transfer_view *view,int64_t x,int64_t y)
{
    if (view->dib->info.height>0) y=view->height-1-y;
    return view->dib->pixels+(size_t)y*view->dib->stride+(size_t)x*4;
}
static int wine_gdi_transfer_access(const struct wine_gdi_transfer_view *view,int32_t x,int32_t y,
                                    const struct wine_gdi_transfer_rect *clip,unsigned access)
{
    const size_t bytes=(size_t)(clip->x1-clip->x0)*4;
    for (int64_t line=clip->y0; line<clip->y1; ++line)
        if (!guest_can_access(wine_gdi_transfer_row(view,x+clip->x0,y+line),bytes,access)) return 0;
    return 1;
}

static int wine_gdi_bitblt(uint64_t dst,int32_t dx,int32_t dy,int32_t width,int32_t height,
                           uint64_t src,int32_t sx,int32_t sy,uint32_t rop,uint32_t bg,uint32_t flags)
{
    if (rop!=0x00cc0020u || bg || flags || width<0 || height<0) return 0;
    struct wine_gdi_transfer_view source,target;
    struct wine_gdi_transfer_rect clip={0,0,width,height};
    int result=0;
    begin_mapping();
    wine_gdi_lock();
    if (!wine_gdi_transfer_view(src,&source) || !wine_gdi_transfer_view(dst,&target) ||
        source.dib==target.dib || (source.dib->section && target.dib->section)) goto done;
    wine_gdi_transfer_clip(&clip,sx,sy,&source);
    wine_gdi_transfer_clip(&clip,dx,dy,&target);
    if (clip.x0>=clip.x1 || clip.y0>=clip.y1) { result=1; goto done; }
    /* Validate every row of both sides before any write. Two independent
     * section handles could alias one object, so both-section transfer fails. */
    if (!wine_gdi_transfer_access(&source,sx,sy,&clip,READ) ||
        !wine_gdi_transfer_access(&target,dx,dy,&clip,WRITE)) goto done;
    uint32_t row[64];
    const size_t bytes=(size_t)(clip.x1-clip.x0)*4;
    for (int64_t line=clip.y0; line<clip.y1; ++line) {
        const uintptr_t in=wine_gdi_transfer_row(&source,sx+clip.x0,sy+line);
        const uintptr_t out=wine_gdi_transfer_row(&target,dx+clip.x0,dy+line);
        for (size_t at=0; at<bytes;) {
            const size_t remain=bytes-at, size=remain>sizeof(row) ? sizeof(row) : remain;
            /* Pinned Wine 32-bit SRCCOPY stores all four bytes. */
            guest_read(row,in+at,size);
            guest_write(out+at,row,size);
            at+=size;
        }
    }
    result=1;
done:
    wine_gdi_unlock();
    end_mapping();
    return result;
}
