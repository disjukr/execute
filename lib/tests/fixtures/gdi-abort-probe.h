static BOOL CALLBACK check_abort_callback(HDC dc, INT status)
{
    ExitProcess(140);
}

static void check_gdi_abort_proc(void)
{
    HMODULE gdi = LoadLibraryW(L"gdi32.dll");
    if (!gdi) ExitProcess(141);
    HDC (WINAPI *create_dc)(HDC) = (void *)required(gdi, "CreateCompatibleDC");
    BOOL (WINAPI *delete_dc)(HDC) = (void *)required(gdi, "DeleteDC");
    INT (WINAPI *set_abort)(HDC, ABORTPROC) = (void *)required(gdi, "SetAbortProc");
    HDC dc = create_dc(NULL);
    if (!dc || set_abort(NULL, check_abort_callback) ||
        !set_abort(dc, check_abort_callback) || !set_abort(dc, NULL) || !delete_dc(dc) ||
        set_abort(dc, check_abort_callback))
        ExitProcess(142);
}
