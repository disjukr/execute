/* Follow Wine win32u/painting.c NtUserScrollDC: move the surviving
 * rectangle, then report the newly exposed part in the caller's region.
 * BitBlt applies the destination DC clip and handles overlapping sources. */
BOOL WINAPI ScrollDC(HDC dc,INT dx,INT dy,const RECT *scroll,const RECT *clip,HRGN update,RECT *area)
{
    RECT bounds,source,dest,visible;
    if (GetClipBox(dc,&bounds)==ERROR) return FALSE;
    if (clip) IntersectRect(&bounds,&bounds,clip);
    source=scroll ? *scroll : bounds;
    visible=source;
    IntersectRect(&visible,&visible,&bounds);
    dest=source;
    OffsetRect(&dest,dx,dy);
    IntersectRect(&dest,&dest,&bounds);
    if (!IsRectEmpty(&dest) && (dx || dy) &&
        !BitBlt(dc,dest.left,dest.top,dest.right-dest.left,dest.bottom-dest.top,
            dc,dest.left-dx,dest.top-dy,SRCCOPY)) return FALSE;
    if (!area && !update) return TRUE;
    HRGN moved=CreateRectRgnIndirect(&dest);
    HRGN damage=update ? update : CreateRectRgn(0,0,0,0);
    BOOL ok=damage && moved &&
        SetRectRgn(damage,visible.left,visible.top,visible.right,visible.bottom) &&
        CombineRgn(damage,damage,moved,RGN_DIFF)!=ERROR;
    if (ok && area) ok=GetRgnBox(damage,area)!=ERROR;
    if (damage && !update) DeleteObject(damage);
    if (moved) DeleteObject(moved);
    return ok;
}

BOOL WINAPI AdjustWindowRectEx(RECT *rect,DWORD style,BOOL menu,DWORD ex_style)
{
    return AdjustWindowRectExForDpi(rect,style,menu,ex_style,GetDpiForSystem());
}
