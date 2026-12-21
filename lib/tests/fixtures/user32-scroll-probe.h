/* Use two non-overlapping direct children and keep their relative coordinates
 * in the parent client space. Both tests enter through the USER32 exports. */
static RECT child_position(HWND parent,HWND child)
{
    RECT rect;
    if (!GetWindowRect(child,&rect)) ExitProcess(2730);
    MapWindowPoints(NULL,parent,(POINT *)&rect,2);
    return rect;
}

static void check_scroll_children(HWND parent,HWND first,HWND other)
{
    HMODULE user=GetModuleHandleW(L"user32.dll");
    BOOL (WINAPI *scroll)(HWND,int,int,const RECT *,const RECT *)=(void *)GetProcAddress(user,"ScrollWindow");
    int (WINAPI *extended)(HWND,int,int,const RECT *,const RECT *,HRGN,RECT *,UINT)=
        (void *)GetProcAddress(user,"ScrollWindowEx");
    RECT a=child_position(parent,first),b=child_position(parent,other);
    RECT range={a.left+1,a.top+1,a.left+5,a.top+5},clip={0,0,2,2};
    if (!scroll || !extended || !scroll(parent,2,1,&range,NULL)) ExitProcess(2731);
    RECT current=child_position(parent,first);
    if (current.left!=a.left || current.top!=a.top) ExitProcess(2732);
    if (!extended(parent,3,1,&range,NULL,NULL,NULL,SW_SCROLLCHILDREN)) ExitProcess(2733);
    current=child_position(parent,first);
    if (current.left!=a.left+3 || current.top!=a.top+1) ExitProcess(2734);
    current=child_position(parent,other);
    if (current.left!=b.left || current.top!=b.top) ExitProcess(2735);
    /* A clip bounds the pixel copy, not the children being scrolled. */
    if (!scroll(parent,5,-1,NULL,&clip)) ExitProcess(2736);
    current=child_position(parent,first);
    if (current.left!=a.left+8 || current.top!=a.top) ExitProcess(2737);
    current=child_position(parent,other);
    if (current.left!=b.left+5 || current.top!=b.top-1) ExitProcess(2738);
}
