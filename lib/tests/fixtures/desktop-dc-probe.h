static void check_compact_path(HMODULE gdi,HDC dc)
{
    HMODULE sh=LoadLibraryW(L"shlwapi.dll");
    BOOL (WINAPI *compact)(HDC,LPWSTR,UINT)=(void *)GetProcAddress(sh,"PathCompactPathW");
    BOOL (WINAPI *extent)(HDC,LPCWSTR,INT,SIZE *)=(void *)GetProcAddress(gdi,"GetTextExtentPoint32W");
    if (!compact || !extent) ExitProcess(1778);
    WCHAR path[MAX_PATH],plain[MAX_PATH];
    static const WCHAR full[]=L"C:\\long directory\\data.txt",name[]=L"abcdefg";
    static const WCHAR suffix[]=L"\\data.txt";
    SIZE drive,dots,tail,first;
    if (!extent(dc,L"C:",2,&drive) || !extent(dc,L"...",3,&dots) ||
        !extent(dc,suffix,9,&tail) || !extent(dc,L"a",1,&first)) ExitProcess(1779);
    for (int i=0;i<sizeof(full)/sizeof(WCHAR);++i) path[i]=full[i];
    if (compact(dc,NULL,20) || !compact(NULL,path,~0u) ||
        !compact(dc,path,drive.cx+dots.cx+tail.cx)) ExitProcess(1780);
    static const WCHAR expected[]=L"C:...\\data.txt";
    for (int i=0;i<sizeof(expected)/sizeof(WCHAR);++i)
        if (path[i]!=expected[i]) ExitProcess(1781);
    for (int i=0;i<sizeof(name)/sizeof(WCHAR);++i) plain[i]=name[i];
    if (!compact(dc,plain,first.cx+dots.cx) || plain[0]!='a' || plain[1]!='.' ||
        plain[2]!='.' || plain[3]!='.' || plain[4]) ExitProcess(1782);
}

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
    check_compact_path(gdi,memory);
    if (!memory || !display || WindowFromDC(memory) || WindowFromDC(display) ||
        !destroy(memory) || !destroy(display)) ExitProcess(1415);
}
