static void check_icon_rendering(void)
{
    HMODULE user=GetModuleHandleW(L"user32.dll"), gdi=GetModuleHandleW(L"gdi32.dll");
    BOOL (WINAPI *transform)(POINT *,DPI_AWARENESS_CONTEXT,DPI_AWARENESS_CONTEXT)=
        (void *)required(user,MAKEINTRESOURCEA(2557));
    POINT point={-19,157};
    if (!transform(&point,DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2,DPI_AWARENESS_CONTEXT_UNAWARE) ||
        point.x!=-19 || point.y!=157 || transform(&point,(DPI_AWARENESS_CONTEXT)(INT_PTR)-9,
        DPI_AWARENESS_CONTEXT_UNAWARE) || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(152);
    BOOL (WINAPI *draw)(HDC,INT,INT,HICON,INT,INT,UINT,HBRUSH,UINT)=(void *)required(user,"DrawIconEx");
    COLORREF (WINAPI *pixel)(HDC,INT,INT)=(void *)required(gdi,"GetPixel");
    HICON icon=LoadIconW(GetModuleHandleW(NULL),MAKEINTRESOURCEW(101));
    WNDCLASSW cls={.lpfnWndProc=DefWindowProcW,.hbrBackground=(HBRUSH)(UINT_PTR)(COLOR_WINDOW+1),
        .lpszClassName=L"Icon draw test"};
    if (!icon || !RegisterClassW(&cls)) ExitProcess(150);
    HWND hwnd=CreateWindowExW(0,cls.lpszClassName,L"DrawIconEx",WS_POPUP|WS_VISIBLE,5,5,80,60,
        NULL,NULL,NULL,NULL);
    PAINTSTRUCT ps;
    HDC dc=hwnd ? BeginPaint(hwnd,&ps) : NULL;
    if (!dc || !draw(dc,2,3,icon,0,0,0,NULL,DI_NORMAL) ||
        pixel(dc,2,3)!=RGB(32,96,160) || pixel(dc,17,18)!=RGB(32,96,160) ||
        pixel(dc,18,18)!=GetSysColor(COLOR_WINDOW) || !draw(dc,40,5,icon,0,0,0,NULL,DI_NORMAL|DI_DEFAULTSIZE) ||
        pixel(dc,71,36)!=RGB(32,96,160) || pixel(dc,72,36)!=GetSysColor(COLOR_WINDOW) ||
        draw(dc,2,3,icon,0,0,1,NULL,DI_NORMAL) || !EndPaint(hwnd,&ps) || !DestroyWindow(hwnd))
        ExitProcess(151);
}
