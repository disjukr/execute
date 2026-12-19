/* The desktop owns borrowed screen DCs. Memory DCs and independent
 * display DCs have no USER window, even with identical metrics. */
static void check_desktop_dc(HMODULE gdi)
{
    HMODULE user=GetModuleHandleW(L"user32.dll");
    HDC (WINAPI *get_window_dc)(HWND)=(void *)GetProcAddress(user,"GetWindowDC");
    BOOL (WINAPI *origin)(HDC,POINT *)=(void *)GetProcAddress(gdi,"GetDCOrgEx");
    HDC (WINAPI *compatible)(HDC)=(void *)GetProcAddress(gdi,"CreateCompatibleDC");
    HDC (WINAPI *create)(LPCWSTR,LPCWSTR,LPCWSTR,const DEVMODEW *)=(void *)GetProcAddress(gdi,"CreateDCW");
    BOOL (WINAPI *destroy)(HDC)=(void *)GetProcAddress(gdi,"DeleteDC");
    HWND desktop=GetDesktopWindow();
    if (!desktop || !get_window_dc || !origin || !compatible || !create || !destroy) ExitProcess(1410);
    for (unsigned i=0;i<4;i++) {
        HWND target=(i&1) ? desktop : NULL;
        HDC screen=i<2 ? GetDC(target) : get_window_dc(target);
        POINT pos={17,23};
        if (!screen || WindowFromDC(screen)!=desktop || !origin(screen,&pos) || pos.x || pos.y ||
            !ReleaseDC(target,screen) || WindowFromDC(screen)) ExitProcess(1411+i);
    }
    HDC memory=compatible(NULL),display=create(L"DISPLAY",NULL,NULL,NULL);
    if (!memory || !display || WindowFromDC(memory) || WindowFromDC(display) ||
        !destroy(memory) || !destroy(display)) ExitProcess(1415);
}
