/* Predefined controls can own hidden top-level DCs. Register them lazily
 * even when the first request comes through CreateWindowExA. */
static void check_stock_windows(void)
{
    const DWORD style=WS_OVERLAPPEDWINDOW|WS_CLIPSIBLINGS|WS_CLIPCHILDREN;
    HWND hidden=CreateWindowExA(0,"STATIC","Offscreen",style,0,0,64,64,NULL,NULL,NULL,NULL);
    if (!hidden || IsWindowVisible(hidden) || IsWindowUnicode(hidden)) ExitProcess(202);
    HDC dc=GetDC(hidden);
    char title[24];
    if (!dc || WindowFromDC(dc)!=hidden || GetWindowTextA(hidden,title,sizeof(title))!=9 ||
        title[0]!='O' || title[8]!='n' || title[9] || !ReleaseDC(hidden,dc)) ExitProcess(203);
    HWND wide=CreateWindowExW(0,L"Static",L"Second",WS_POPUP,0,0,32,32,NULL,NULL,NULL,NULL);
    if (!wide || !IsWindowUnicode(wide) || IsWindowUnicode(hidden)) ExitProcess(204);
    HWND child=CreateWindowExA(0,"Static","Label",WS_CHILD,1,2,25,12,wide,(HMENU)42,NULL,NULL);
    if (!child || IsWindowUnicode(child) || GetWindowTextA(child,title,sizeof(title))!=5 ||
        title[0]!='L' || title[4]!='l' || title[5]) ExitProcess(205);
    if (!DestroyWindow(child) || !DestroyWindow(wide) || !DestroyWindow(hidden)) ExitProcess(206);
}
