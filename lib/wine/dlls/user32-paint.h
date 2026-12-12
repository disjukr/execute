BOOL WINAPI InvalidateRect(HWND hwnd,const RECT *area,BOOL erase)
{
#ifdef _WIN64
    if (area) {
        RECT bounds=*area;
        return !!GuiRequest(hwnd,GUI_UPDATE_RECT,
            UPDATE_RECT_INVALIDATE|UPDATE_RECT_HAS_RECT|(erase ? UPDATE_RECT_ERASE : 0),
            (unsigned *)&bounds);
    }
#endif
    return GuiRequest(hwnd,GUI_INVALIDATE,erase ? GUEST_INVALIDATE_ERASE : 0,NULL);
}

#ifdef _WIN64
BOOL WINAPI ValidateRect(HWND hwnd,const RECT *area)
{
    RECT bounds=area ? *area : (RECT){0};
    return !!GuiRequest(hwnd,GUI_UPDATE_RECT,
        UPDATE_RECT_VALIDATE|(area ? UPDATE_RECT_HAS_RECT : 0),(unsigned *)&bounds);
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
#endif
