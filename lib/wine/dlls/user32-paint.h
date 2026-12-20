BOOL WINAPI InvalidateRect(HWND hwnd,const RECT *area,BOOL erase)
{
    if (area) {
        RECT bounds=*area;
        return !!GuiRequest(hwnd,GUI_UPDATE_RECT,
            UPDATE_RECT_INVALIDATE|UPDATE_RECT_HAS_RECT|(erase ? UPDATE_RECT_ERASE : 0),
            (unsigned *)&bounds);
    }
    return GuiRequest(hwnd,GUI_INVALIDATE,erase ? GUEST_INVALIDATE_ERASE : 0,NULL);
}

BOOL WINAPI ValidateRect(HWND hwnd,const RECT *area)
{
    RECT bounds=area ? *area : (RECT){0};
    return !!GuiRequest(hwnd,GUI_UPDATE_RECT,
        UPDATE_RECT_VALIDATE|(area ? UPDATE_RECT_HAS_RECT : 0),(unsigned *)&bounds);
}

/* The update region belongs to USER, while the caller's HRGN belongs to
 * GDI. Apply its bands through the same client-coordinate region operations
 * as InvalidateRect and ValidateRect, preserving holes and disjoint pieces. */
static BOOL update_window_region(HWND hwnd,HRGN region,BOOL invalidate,BOOL erase)
{
    if (!hwnd || !IsWindow(hwnd)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    /* Windows treats both NULL and the whole-window HRGN sentinel as full. */
    if ((UINT_PTR)region<=1)
        return invalidate ? InvalidateRect(hwnd,NULL,erase) : ValidateRect(hwnd,NULL);

    RECT bounds;
    switch (GetRgnBox(region,&bounds)) {
    case ERROR:
        /* An invalid region leaves the update region unchanged on Windows. */
        SetLastError(ERROR_INVALID_HANDLE);
        return TRUE;
    case NULLREGION:
        return TRUE;
    case SIMPLEREGION:
        return invalidate ? InvalidateRect(hwnd,&bounds,erase) : ValidateRect(hwnd,&bounds);
    }
    DWORD size=GetRegionData(region,0,NULL);
    if (!size) return FALSE;
    RGNDATA *data=HeapAlloc(GetProcessHeap(),0,size);
    if (!data) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    BOOL ok=!!GetRegionData(region,size,data);
    const RECT *rects=(const RECT *)data->Buffer;
    for (DWORD i=0;ok && i<data->rdh.nCount;i++)
        ok=invalidate ? InvalidateRect(hwnd,rects+i,erase) : ValidateRect(hwnd,rects+i);
    HeapFree(GetProcessHeap(),0,data);
    return ok;
}

BOOL WINAPI InvalidateRgn(HWND hwnd,HRGN region,BOOL erase)
{
    return update_window_region(hwnd,region,TRUE,erase);
}

BOOL WINAPI ValidateRgn(HWND hwnd,HRGN region)
{
    return update_window_region(hwnd,region,FALSE,FALSE);
}

BOOL WINAPI GetUpdateRect(HWND hwnd,RECT *area,BOOL erase)
{
    RECT bounds={0};
    unsigned state=GuiRequest(hwnd,GUI_UPDATE_RECT,
        UPDATE_RECT_QUERY|(erase ? UPDATE_RECT_ERASE : 0),(unsigned *)&bounds);
    if (!(state&UPDATE_RECT_OK)) return FALSE;
    if (area) *area=bounds;

    if (state&UPDATE_RECT_NEEDS_ERASE) {
        HDC dc=GetDC(hwnd);
        WNDPROC proc=window_procedure(hwnd);
        const BOOL erased=dc && proc && CallWindowProcW(proc,hwnd,WM_ERASEBKGND,(WPARAM)dc,0);
        if (dc) ReleaseDC(hwnd,dc);
        if (!erased) GuiRequest(hwnd,GUI_UPDATE_RECT,UPDATE_RECT_RESTORE_ERASE,(unsigned *)&bounds);
        /* An erase handler can validate or destroy its own window. */
        state=GuiRequest(hwnd,GUI_UPDATE_RECT,UPDATE_RECT_QUERY,(unsigned *)&bounds);
    }
    return !!(state&UPDATE_RECT_PENDING);
}
