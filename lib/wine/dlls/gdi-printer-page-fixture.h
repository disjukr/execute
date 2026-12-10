/* A single private printable-area, top-down BGRX page of at most 1 MiB.
 * No Windows print job is advertised and no snapshot leaves the guest here. */
#define FIXTURE_PRINTER_PAGE_MAX_BYTES (1024u*1024u)

static BOOL begin_printer_page(HDC hdc, SIZE_T cap)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    struct printer_device *printer=as_printer_device(dc);
    BOOL ok=FALSE;
    if (printer && printer->base.tid==GetCurrentThreadId() && !printer->base.bitmap) {
        RECT area=printer->metrics.printable_pixels;
        INT width=area.right-area.left, height=area.bottom-area.top;
        if (width>0 && height>0 && (UINT64)width*height*4<=cap) {
            void *pixels=NULL;
            HBITMAP bitmap=allocate_bitmap(width,-height,32,TRUE,0,0,NULL,0,&pixels);
            if (bitmap) {
                /* Publish only after every byte of the owned raster is initialized. */
                gdi_memset(pixels,255,(SIZE_T)width*height*4);
                printer->base.bitmap=GDI_inc_ref_count(bitmap);
                ok=printer->base.bitmap!=NULL;
                if (!ok) NtGdiDeleteObjectApp(bitmap);
            }
        }
    }
    release_dc_ptr(dc);
    return ok;
}

#ifdef EXECUTE_TEST_GDI_PRINTER_METRICS
BOOL WINAPI BeginFixturePrinterPage(HDC hdc)
{
    return begin_printer_page(hdc, FIXTURE_PRINTER_PAGE_MAX_BYTES);
}

#endif

static void drop_printer_page(struct printer_device *printer)
{
    HBITMAP bitmap=printer->base.bitmap;
    if (!bitmap) return;
    printer->base.bitmap=NULL;
    GDI_dec_ref_count(bitmap);
    NtGdiDeleteObjectApp(bitmap);
}

#ifdef EXECUTE_TEST_GDI_PRINTER_METRICS
BOOL WINAPI EndFixturePrinterPage(HDC hdc,void *out,DWORD bytes)
{
    if (!out || !bytes || bytes>FIXTURE_PRINTER_PAGE_MAX_BYTES) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    struct printer_device *printer=as_printer_device(dc);
    BOOL ok=FALSE;
    if (printer && printer->base.tid==GetCurrentThreadId() && printer->base.bitmap) {
        struct dib_bitmap *bitmap=GDI_GetObjPtr(printer->base.bitmap,NTGDI_OBJ_BITMAP);
        if (bitmap) {
            SIZE_T size=(SIZE_T)bitmap->stride*bitmap_height(bitmap);
            if (size==bytes) {
                /* The fixture caller owns this exact-sized destination. Never
                 * expose the retained HBITMAP or its backing pointer. */
                region_memcpy(out,bitmap->bits,size);
                ok=TRUE;
            }
            GDI_ReleaseObj(printer->base.bitmap);
        }
        if (ok) drop_printer_page(printer);
    }
    release_dc_ptr(dc);
    return ok;
}
#endif
