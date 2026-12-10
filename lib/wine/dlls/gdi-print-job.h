/* Wine dispatches document operations through the physical device. Display and
 * memory DCs retain the null driver's results. */
static INT print_status(unsigned status)
{
    if (!status) return 1;
    SetLastError(status);
    return SP_ERROR;
}

INT WINAPI StartDocW(HDC hdc, const DOCINFOW *info)
{
    DC *dc = get_dc_ptr(hdc);
    if (!dc) return SP_ERROR;
    ABORTPROC callback = (ABORTPROC)(UINT_PTR)dc->attr->abort_proc;
    release_dc_ptr(dc);
    if (callback && !callback(hdc, 0)) return 0;
    dc = get_dc_ptr(hdc);
    if (!dc) return SP_ERROR;
    struct printer_device *printer = as_printer_device(dc);
    if (!printer) { release_dc_ptr(dc); return 0; }
    BOOL ready = printer->base.tid == GetCurrentThreadId() && !printer->document;
    release_dc_ptr(dc);
    if (!ready) return print_status(ERROR_INVALID_HANDLE);
    if (!info || info->cbSize < sizeof(*info)) return print_status(ERROR_INVALID_PARAMETER);
    if ((info->lpszOutput && *info->lpszOutput) || (info->lpszDatatype && *info->lpszDatatype) || info->fwType)
        return print_status(ERROR_NOT_SUPPORTED);
    if (info->lpszDocName) {
        unsigned length = 0;
        while (length < 256 && info->lpszDocName[length]) length++;
        if (length == 256) return print_status(ERROR_INVALID_PARAMETER);
    }
    unsigned status = GuiRequest((HWND)hdc, GUI_GUEST_PRINT, GUEST_PRINT_START, (unsigned *)info->lpszDocName);
    if (status) return print_status(status);
    dc = get_dc_ptr(hdc);
    if (dc) {
        printer = as_printer_device(dc);
        if (printer) printer->document = TRUE;
        release_dc_ptr(dc);
        if (printer) return 1;
    }
    GuiRequest((HWND)hdc, GUI_GUEST_PRINT, GUEST_PRINT_ABORT, NULL);
    return print_status(ERROR_INVALID_HANDLE);
}

static INT print_page(HDC hdc, BOOL start)
{
    DC *dc = get_dc_ptr(hdc);
    if (!dc) return SP_ERROR;
    struct printer_device *printer = as_printer_device(dc);
    if (!printer) { release_dc_ptr(dc); return start ? 1 : 0; }
    if (printer->base.tid != GetCurrentThreadId() || !printer->document ||
        start == !!printer->base.bitmap) {
        release_dc_ptr(dc);
        return print_status(ERROR_INVALID_HANDLE);
    }
    if (start) {
        release_dc_ptr(dc);
        return begin_printer_page(hdc, 16000000) ? 1 : print_status(ERROR_NOT_ENOUGH_MEMORY);
    }

    HBITMAP handle = printer->base.bitmap;
    struct dib_bitmap *bitmap = GDI_GetObjPtr(handle, NTGDI_OBJ_BITMAP);
    struct { DWORD size; const void *pixels; } page = {0};
    void *copy = NULL;
    if (bitmap) {
        page.size = bitmap->stride * bitmap_height(bitmap);
        copy = malloc(page.size);
        if (copy) region_memcpy(copy, bitmap->bits, page.size);
        GDI_ReleaseObj(handle);
    }
    if (copy) drop_printer_page(printer);
    release_dc_ptr(dc);
    if (!copy) return print_status(ERROR_NOT_ENOUGH_MEMORY);
    page.pixels = copy;
    unsigned status = GuiRequest((HWND)hdc, GUI_GUEST_PRINT, GUEST_PRINT_PAGE, (unsigned *)&page);
    free(copy);
    if (status) AbortDoc(hdc);
    return print_status(status);
}

INT WINAPI StartPage(HDC hdc) { return print_page(hdc, TRUE); }
INT WINAPI EndPage(HDC hdc) { return print_page(hdc, FALSE); }

static INT finish_print(HDC hdc, BOOL abort)
{
    DC *dc = get_dc_ptr(hdc);
    if (!dc) return SP_ERROR;
    struct printer_device *printer = as_printer_device(dc);
    if (!printer) { release_dc_ptr(dc); return 0; }
    if (printer->base.tid != GetCurrentThreadId() || !printer->document ||
        (!abort && printer->base.bitmap)) {
        release_dc_ptr(dc);
        return print_status(ERROR_INVALID_HANDLE);
    }
    drop_printer_page(printer);
    printer->document = FALSE;
    release_dc_ptr(dc);
    return print_status(GuiRequest((HWND)hdc, GUI_GUEST_PRINT, abort ? GUEST_PRINT_ABORT : GUEST_PRINT_END, NULL));
}

INT WINAPI EndDoc(HDC hdc) { return finish_print(hdc, FALSE); }
INT WINAPI AbortDoc(HDC hdc) { return finish_print(hdc, TRUE); }
