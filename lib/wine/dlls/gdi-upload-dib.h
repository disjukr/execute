/* User DIB uploads follow Wine win32u/dib.c's scan origin and clipping rules.
 * Normalize the supported RGB formats to the compact driver's 8/32-bit
 * surfaces before using its existing GDI raster and destination clipping. */
struct upload_dib {
    unsigned width, height, depth, stride, colors;
    BOOL top_down, bitfields;
    const RGBQUAD *table;
    DWORD masks[3];
    unsigned shift[3], length[3];
};

static BOOL read_upload_dib(const BITMAPINFO *info,UINT usage,struct upload_dib *dib)
{
    if (!info || usage!=DIB_RGB_COLORS) return FALSE;
    const BITMAPINFOHEADER *h=&info->bmiHeader;
    UINT stride;
    if (h->biSize<sizeof(*h) || h->biPlanes!=1 ||
        !bitmap_layout(h->biWidth,h->biHeight,h->biBitCount,&stride)) return FALSE;
    unsigned depth=h->biBitCount;
    if (depth!=1 && depth!=4 && depth!=8 && depth!=16 && depth!=24 && depth!=32) return FALSE;
    BOOL bitfields=h->biCompression==BI_BITFIELDS;
    if (h->biCompression!=BI_RGB && !(bitfields && (depth==16 || depth==32))) return FALSE;
    if (bitfields && h->biSize!=sizeof(*h) && h->biSize<sizeof(*h)+3*sizeof(DWORD)) return FALSE;
    *dib=(struct upload_dib){
        .width=h->biWidth,.height=h->biHeight<0 ? -h->biHeight : h->biHeight,
        .depth=depth,.stride=stride,
        .top_down=h->biHeight<0,.bitfields=bitfields,
        .table=(const RGBQUAD *)((const BYTE *)info+h->biSize),
        .masks={0x7c00,0x03e0,0x001f},
    };
    if (depth<=8) {
        unsigned colors=1u<<depth;
        if (h->biClrUsed>colors) return FALSE;
        dib->colors=h->biClrUsed ? h->biClrUsed : colors;
    }
    if (bitfields) {
        const DWORD *masks=(const DWORD *)(h+1);
        for (unsigned i=0;i<3;i++) dib->masks[i]=masks[i];
    }
    if (bitfields || depth==16) {
        if ((dib->masks[0]&dib->masks[1]) || (dib->masks[1]&dib->masks[2]) ||
            (dib->masks[2]&dib->masks[0])) return FALSE;
        for (unsigned i=0;i<3;i++) {
            DWORD mask=dib->masks[i];
            if (!mask || (depth==16 && mask>0xffff)) return FALSE;
            unsigned shift=__builtin_ctz(mask), length=__builtin_popcount(mask);
            DWORD field=mask>>shift;
            if (field&(field+1)) return FALSE;
            dib->shift[i]=shift;
            dib->length[i]=length;
        }
    }
    return TRUE;
}

static BYTE upload_color_field(DWORD pixel, const struct upload_dib *dib, unsigned channel)
{
    unsigned length=dib->length[channel];
    DWORD value=(pixel&dib->masks[channel])>>dib->shift[channel];
    if (length>=8) return value>>(length-8);
    /* Wine's dibdrv expands a channel by repeating its high bits. */
    value <<= 8-length;
    return value | (value>>length);
}

static BOOL draw_uploaded_dib(DC *dc,const struct upload_dib *dib,const void *bits,unsigned rows,
                              const blit_span *dst,const blit_span *src,DWORD rop,BOOL mapped)
{
    paint_target target;
    if (!get_paint_target(dc,&target)) return FALSE;
    BOOL result=FALSE;
    unsigned op=(rop>>16)&255, low=op&15, high=op>>4;
    raster_brush brush;
    brush.handle=NULL;
    BOOL pattern=low!=high;
    BYTE *storage=NULL;
    if (pattern && (!prepare_brush(&target,dc->hBrush,dc,&brush) || brush.hollow ||
        (brush.hatch && brush.hatch_transparent))) goto done;

    BOOL indexed=dib->depth<=8;
    if (!indexed && dib->width>INT_MAX/4) goto done;
    unsigned stride=dib->width*(indexed ? 1 : 4);
    if (rows>~(SIZE_T)0/stride) goto done;
    if (!(storage=malloc((SIZE_T)stride*rows))) goto done;
    RGBQUAD colors[256];
    if (indexed) __stosb((BYTE *)colors,0,sizeof(colors));
    for (unsigned i=0;i<dib->colors;i++) colors[i]=dib->table[i];
    for (unsigned y=0;y<rows;y++) {
        const BYTE *in=(const BYTE *)bits+(SIZE_T)(dib->top_down ? y : rows-1-y)*dib->stride;
        BYTE *out=storage+(SIZE_T)y*stride;
        if (dib->depth==8 || (dib->depth==32 && !dib->bitfields)) {
            __movsb(out,in,stride);
            continue;
        }
        for (unsigned x=0;x<dib->width;x++) {
            if (dib->depth==1) out[x]=(in[x/8]>>(7-x%8))&1;
            else if (dib->depth==4) out[x]=(in[x/2]>>(x%2 ? 0 : 4))&15;
            else if (dib->depth==24)
                ((DWORD *)out)[x]=in[3*x] | in[3*x+1]<<8 | in[3*x+2]<<16;
            else {
                DWORD pixel=dib->depth==16 ? ((const WORD *)in)[x] : ((const DWORD *)in)[x];
                ((DWORD *)out)[x]=upload_color_field(pixel,dib,2) |
                    upload_color_field(pixel,dib,1)<<8 | upload_color_field(pixel,dib,0)<<16;
            }
        }
    }
    dib_info source={
        .stride=stride,.bit_count=indexed ? 8 : 32,.color_table_size=indexed ? 256 : 0,
        .color_table=colors,.bits.ptr=storage,
    };
    RECT bounds={0,0,dib->width,rows};
    result=copy_dib(dc,&bounds,&target,&source,indexed ? COPY_INDEX8 : COPY_BGRX,
                    dst,src,mapped,op,pattern ? &brush : NULL);
    if (result && dc->physDev!=&dc->nulldrv && !as_printer_device(dc)) {
        browser_device *view=(browser_device *)dc->physDev;
        if (view->window_backing) InterlockedIncrement(&view->window_backing->upload_serial);
    }
done:
    if (storage) free(storage);
    if (brush.handle) GDI_ReleaseObj(brush.handle);
    release_paint_target(&target);
    return result;
}

static BOOL upload_source_span(INT64 x,INT64 y,int width,int height,blit_span *span)
{
    INT64 right=x+width, bottom=y+height;
    if (width==INT_MIN || height==INT_MIN || x<INT_MIN || y<INT_MIN || x>INT_MAX || y>INT_MAX ||
        right<INT_MIN || bottom<INT_MIN || right>INT_MAX || bottom>INT_MAX) return FALSE;
    *span=(blit_span){width<0 ? right+1 : x,height<0 ? bottom+1 : y,
                      width<0 ? -width : width,height<0 ? -height : height,width<0,height<0};
    return TRUE;
}

INT WINAPI StretchDIBits(HDC hdc,INT x,INT y,INT width,INT height,INT sx,INT sy,INT sw,INT sh,
                         const void *bits,const BITMAPINFO *info,UINT usage,DWORD rop)
{
    struct upload_dib dib;
    if (!bits) return 0;
    if (!read_upload_dib(info,usage,&dib)) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    rop &= ~NOMIRRORBITMAP;
    if (rop&0xff000000u || !width || !height || !sw || !sh) return 0;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    blit_span dst,src;
    INT result=0;
    if (!map_blit_span(dc,x,y,width,height,&dst)) goto done;
    INT64 source_y=sy;
    BOOL from_origin=!sx && !sy && !dst.reverse_x && !dst.reverse_y && sw==dst.w && sh==dst.h;
    if (rop!=SRCCOPY || from_origin) {
        if (dst.w==1 && sw>1) sw--;
        if (dst.h==1 && sh>1) sh--;
    }
    if (!dib.top_down || (rop==SRCCOPY && !from_origin)) source_y=(INT64)dib.height-sy-sh;
    if (!upload_source_span(sx,source_y,sw,sh,&src)) goto done;
    RECT bounds={0,0,dib.width,dib.height};
    RECT visible=copy_visible_rect(&bounds,src.x,src.y,src.w,src.h);
    if (clip_rect_empty(&visible)) goto done;
    if ((!dst.w || !dst.h) || draw_uploaded_dib(dc,&dib,bits,dib.height,&dst,&src,rop,
            !identity_mapping(dc) || dst.reverse_x || dst.reverse_y || src.reverse_x || src.reverse_y))
        result=rop!=SRCCOPY && dib.top_down ? -(INT)dib.height : dib.height;
done:
    release_dc_ptr(dc);
    return result;
}

/* For DIB_RGB_COLORS the target bitmap owns its palette. A scratch DC keeps
 * the caller's clip, mapping and object selection out of the upload. Wine's
 * set_di_bits counts startscan from the bottom even for top-down sources. */
INT WINAPI SetDIBits(HDC hdc,HBITMAP bitmap,UINT start,UINT scans,const void *bits,
                     const BITMAPINFO *info,UINT usage)
{
    struct upload_dib dib;
    if (!bits || !bitmap || !read_upload_dib(info,usage,&dib)) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (start>=dib.height || !scans || scans>INT_MAX) return 0;
    if (!dib.top_down) scans=min(scans,dib.height-start);
    unsigned rows=min(scans,dib.height);
    HDC memory=CreateCompatibleDC(NULL);
    if (!memory) return 0;
    HGDIOBJ old=SelectObject(memory,bitmap);
    BOOL ok=FALSE;
    if (old) {
        DC *dc=get_dc_ptr(memory);
        if (dc) {
            blit_span dst={0,(INT)dib.height-(INT)start-(INT)scans,dib.width,rows};
            blit_span src={0,0,dib.width,rows};
            ok=draw_uploaded_dib(dc,&dib,bits,rows,&dst,&src,SRCCOPY,FALSE);
            release_dc_ptr(dc);
        }
        SelectObject(memory,old);
    }
    DeleteDC(memory);
    return ok ? scans : 0;
}

/* Wine gdi32/objects.c and win32u/dib.c use the requested dimensions
 * for allocation. With CBM_INIT the separate info describes the source. */
HBITMAP WINAPI CreateDIBitmap(HDC hdc,const BITMAPINFOHEADER *header,DWORD init,const void *bits,
                             const BITMAPINFO *info,UINT usage)
{
    if (!header) return NULL;
    INT width,height;
    if (header->biSize==sizeof(BITMAPCOREHEADER)) {
        const BITMAPCOREHEADER *core=(const BITMAPCOREHEADER *)header;
        width=core->bcWidth;
        height=core->bcHeight;
    } else if (header->biSize>=sizeof(*header)) {
        if (header->biCompression==BI_JPEG || header->biCompression==BI_PNG) return NULL;
        width=header->biWidth;
        height=header->biHeight;
    } else return NULL;
    if (!width || !height) return get_default_bitmap();
    if (width<0 || height==INT_MIN || usage>DIB_PAL_COLORS+1) return NULL;
    if (height<0) height=-height;
    HBITMAP bitmap=hdc ? CreateCompatibleBitmap(hdc,width,height) : CreateBitmap(width,height,1,1,NULL);
    if (bitmap && (init&CBM_INIT) && !SetDIBits(hdc,bitmap,0,height,bits,info,usage)) {
        DeleteObject(bitmap);
        return NULL;
    }
    return bitmap;
}

INT WINAPI SetDIBitsToDevice(HDC hdc,INT x,INT y,DWORD width,DWORD height,INT sx,INT sy,
                             UINT start,UINT scans,const void *bits,const BITMAPINFO *info,UINT usage)
{
    struct upload_dib dib;
    if (!bits) return 0;
    if (!read_upload_dib(info,usage,&dib)) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!scans || start>=dib.height || !width || !height || width>INT_MAX || height>INT_MAX ||
        scans>INT_MAX) return 0;
    if (!dib.top_down) scans=min(scans,dib.height-start);
    INT64 source_y=(INT64)start+scans-sy-height;
    if (source_y>0) {
        if (dib.top_down && source_y>=scans) return scans;
        if (!dib.top_down) {
            if (source_y>=scans) return 0;
            scans-=source_y;
            source_y=0;
        }
    }
    unsigned rows=min(scans,dib.height);
    blit_span src;
    if (!upload_source_span(sx,source_y,width,height,&src)) return 0;
    RECT bounds={0,0,dib.width,rows};
    RECT visible=copy_visible_rect(&bounds,src.x,src.y,src.w,src.h);
    if (clip_rect_empty(&visible)) return 0;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    POINT point;
    BOOL ok=map_point(dc,(POINT){x,y},&point,FALSE);
    if (ok) {
        blit_span dst={point.x,point.y,width,height};
        ok=draw_uploaded_dib(dc,&dib,bits,rows,&dst,&src,SRCCOPY,FALSE);
    }
    release_dc_ptr(dc);
    return ok ? scans : 0;
}

/* GDI+ stores straight-alpha BGRA, whereas window surfaces store RGBA and
 * ordinary GDI DIBs have a reserved high byte. Resolve the destination here
 * to share the same coordinate mapping, clipping and surface lifetime as GDI.
 * Source rows belong to the caller and are independent of the destination. */
BOOL WINAPI ExecuteDrawArgb(HDC hdc,INT x,INT y,INT width,INT height,
                             const BYTE *pixels,INT stride,INT sw,INT sh,BOOL alpha_bitmap)
{
    UINT64 pitch=stride<0 ? -(INT64)stride : stride;
    if (!pixels || sw<=0 || sh<=0 || sw>INT_MAX/4 || pitch<sw*4 ||
        pitch*(sh-1)+(UINT64)sw*4>~(SIZE_T)0 || width<=0 || height<=0) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    BOOL ok=FALSE;
    blit_span dst;
    paint_target target;
    if (!map_blit_span(dc,x,y,width,height,&dst) || !get_paint_target(dc,&target)) goto done;
    HRGN clip_handle=dc->hClipRgn;
    WINEREGION *clip=clip_handle ? GDI_GetObjPtr(clip_handle,NTGDI_OBJ_REGION) : NULL;
    /* Window surfaces are always RGBA. Only a selected DIB has a bit depth. */
    if ((clip_handle && !clip) || (target.bitmap && target.dib.bit_count!=32)) goto cleanup;
    BOOL window=copy_format(&target)==COPY_WINDOW_RGBA;
    /* Preserve GDI+ alpha while double-buffering a glass child into a DDB. */
    if (target.bitmap && target.glass_child) alpha_bitmap=TRUE;
    RECT area=copy_visible_rect(&dc->device_rect,dst.x,dst.y,dst.w,dst.h);
    RECT piece;
    unsigned index=0;
    if (intersect_rect(&area,&area,&dc->attr->vis_rect))
    while (next_clip_rect(clip,&index,&area,&piece)) {
        for (int j=piece.top;j<piece.bottom;++j) {
            INT row=blit_sample(j,dst.y,dst.h,dst.reverse_y,0,sh,FALSE,TRUE,FALSE);
            if ((unsigned)row>=sh) continue;
            const BYTE *in=pixels+(INT64)row*stride;
            BYTE *out=copy_scanline(&target.dib,j);
            for (int i=piece.left;i<piece.right;++i) {
                INT col=blit_sample(i,dst.x,dst.w,dst.reverse_x,0,sw,FALSE,TRUE,TRUE);
                if ((unsigned)col>=sw) continue;
                const BYTE *src=in+4*col;
                if (!src[3]) continue;
                BYTE *d=out+4*i;
                unsigned a=src[3]*255, b=(255-src[3])*(alpha_bitmap ? d[3] : 255);
                for (int k=0;k<3;++k)
                    d[k]=(a*src[window?2-k:k]+b*d[k]+(a+b)/2)/(a+b);
                d[3]=(a+b+127)/255;
            }
        }
    }
    ok=TRUE;
cleanup:
    if (clip) GDI_ReleaseObj(clip_handle);
    release_paint_target(&target);
done:
    release_dc_ptr(dc);
    return ok;
}
