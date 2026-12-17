/* A common client DC has its own default GDI state. The browser raster is
 * shared with the window's painting DC and remains valid across releases. */
HDC WINAPI ExecuteBorrowWindowDC(HWND hwnd)
{
    if (!hwnd) return create_display_metrics_dc(TRUE);
    DC *owner=get_dc_ptr(find_window_dc(hwnd,FALSE));
    if (!owner) return NULL;
    browser_device *surface=(browser_device *)owner->physDev;
    if (!surface->window_backing) {
        struct window_dc_backing *backing=calloc(1,sizeof(*backing));
        if (!backing) { release_dc_ptr(owner); return NULL; }
        backing->refs=1;
        backing->pixels=surface->dib.bits.ptr;
        surface->window_backing=backing;
    }
    DC *dc=alloc_dc_ptr(NTGDI_OBJ_DC);
    if (!dc) { release_dc_ptr(owner); return NULL; }
    browser_device *view=calloc(1,sizeof(*view));
    if (!view || !(dc->hFont=GDI_inc_ref_count(get_system_font()))) {
        free(view);
        free_dc_ptr(dc);
        release_dc_ptr(owner);
        return NULL;
    }
    view->dev=(struct gdi_physdev){&null_driver,dc->physDev,dc->hSelf};
    view->dpi_scale=surface->dpi_scale;
    view->dib.stride=surface->dib.stride;
    view->dib.bits.ptr=surface->window_backing->pixels;
    view->hwnd=hwnd;
    view->tid=GetCurrentThreadId();
    view->window_backing=surface->window_backing;
    view->borrowed_window_dc=TRUE;
    InterlockedIncrement(&view->window_backing->refs);
    dc->attr->vis_rect=dc->device_rect=owner->device_rect;
    dc->physDev=&view->dev;
    const HDC handle=dc->hSelf;
    release_dc_ptr(dc);
    release_dc_ptr(owner);
    return handle;
}

HWND WINAPI ExecuteWindowFromDC(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return NULL;
    HWND hwnd=dc->physDev!=&dc->nulldrv && !as_printer_device(dc) ? ((browser_device *)dc->physDev)->hwnd : NULL;
    release_dc_ptr(dc);
    return hwnd;
}

/* Pixel format belongs to the window, including across GetDC/ReleaseDC. */
INT WINAPI ExecuteWindowPixelFormat(HDC hdc,INT format)
{
    HWND hwnd=ExecuteWindowFromDC(hdc);
    if (!hwnd) return 0;
    DC *dc=get_dc_ptr(DisplayWindowDC(hwnd));
    if (!dc) return 0;
    browser_device *owner=(browser_device *)dc->physDev;
    if (format && !owner->pixel_format) owner->pixel_format=format;
    INT ret=owner->pixel_format;
    release_dc_ptr(dc);
    return ret;
}

BOOL WINAPI ExecuteReturnWindowDC(HWND hwnd,HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    browser_device *view=dc->physDev==&dc->nulldrv ? NULL : (browser_device *)dc->physDev;
    if (!view || !view->borrowed_window_dc || view->hwnd!=hwnd || view->tid!=GetCurrentThreadId()) {
        release_dc_ptr(dc);
        return FALSE;
    }
    free_dc_ptr(dc);
    return TRUE;
}
