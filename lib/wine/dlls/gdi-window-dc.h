/* The server resolves child glass with the paint geometry. A compatible
 * memory DC created via GetDC on the same window sees the same state. */
HDC WINAPI ExecuteBeginWindowPaint(HWND hwnd,UINT *state)
{
    HDC hdc=DisplayWindowDC(hwnd);
    if (!hdc || !state || !GuiRequest(hwnd,GUI_BEGIN_PAINT,0,state)) return NULL;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return NULL;
    browser_device *device=(browser_device *)dc->physDev;
    InterlockedExchange(&device->window_backing->glass_child,!!(state[3]&GUEST_PAINT_GLASS_CHILD));
    release_dc_ptr(dc);
    return hdc;
}

/* A common client DC has its own default GDI state. The browser raster is
 * shared with the window's painting DC and remains valid across releases. */
HDC WINAPI ExecuteBorrowWindowDC(HWND hwnd)
{
    if (!hwnd) return create_display_metrics_dc(TRUE);
    DC *owner=get_dc_ptr(find_window_dc(hwnd,FALSE));
    if (!owner) {
        unsigned rect[4];
        if (!GuiRequest(hwnd,GUI_CLIENT_RECT,1,rect) || !(rect[3]&0x80000000u)) return NULL;
        return create_display_dc(hwnd,rect[0],rect[1],NULL,1,TRUE);
    }
    browser_device *surface=(browser_device *)owner->physDev;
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
    view->hwnd=hwnd;
    view->tid=GetCurrentThreadId();
    view->window_backing=surface->window_backing;
    view->borrowed_window_dc=TRUE;
    InterlockedIncrement(&view->window_backing->refs);
    dc->physDev=&view->dev;
    init_device_font(dc);
    refresh_window_dc(dc); /* The owner DC is still acquired. */
    const HDC handle=dc->hSelf;
    release_dc_ptr(dc);
    release_dc_ptr(owner);
    return handle;
}

ULONG_PTR WindowQuery(HWND,UINT,ULONG_PTR);
HWND WINAPI ExecuteWindowFromDC(HDC hdc)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return NULL;
    browser_device *view=dc->physDev!=&dc->nulldrv && !as_printer_device(dc) ? (browser_device *)dc->physDev : NULL;
    HWND hwnd=view ? view->hwnd : NULL;
    /* GetDC(NULL) borrows the desktop DC. CreateDC(L"DISPLAY") only
     * shares its metrics and has no associated window. Don't hold the
     * GDI lock while asking USER for the session's desktop. */
    BOOL desktop=view && view->display_metrics_only && view->borrowed_window_dc;
    release_dc_ptr(dc);
    return desktop ? (HWND)WindowQuery(NULL,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_DESKTOP) : hwnd;
}

/* A resize can invalidate a borrowed DC's extent before ReleaseDC. Avoid
 * copying a new, possibly larger client rectangle out of an old buffer. */
void *WINAPI ExecuteWindowDCPixels(HWND hwnd,HDC hdc,int width,int height)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return NULL;
    browser_device *view=dc->physDev!=&dc->nulldrv && !as_printer_device(dc) ?
        (browser_device *)dc->physDev : NULL;
    void *bits=NULL;
    if (view && view->hwnd==hwnd && view->tid==GetCurrentThreadId() &&
        dc->device_rect.right==width && dc->device_rect.bottom==height)
        bits=view->dib.bits.ptr;
    release_dc_ptr(dc);
    return bits;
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
