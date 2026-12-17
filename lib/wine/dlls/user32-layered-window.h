/* Mirrors Wine win32u's UpdateLayeredWindow validation and dirty region.
 * GDI owns the shared raster and converts the selected DIB to ImageData. */
__declspec(dllimport) BOOL WINAPI ExecuteLayeredWindowPixels(
    HDC,HDC,const SIZE *,const POINT *,const RECT *,COLORREF,const BLENDFUNCTION *,DWORD);

BOOL WINAPI UpdateLayeredWindowIndirect(HWND hwnd,const UPDATELAYEREDWINDOWINFO *info)
{
    unsigned state[4];
    if (!info || info->cbSize!=sizeof(*info) ||
        (info->dwFlags&~(ULW_ALPHA|ULW_COLORKEY|ULW_OPAQUE|ULW_EX_NORESIZE)) ||
        !GuiRequest(hwnd,GUI_CLIENT_RECT,0,state) || !(state[2]&WS_EX_LAYERED) || state[3]) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD flags=info->dwFlags;
    const BLENDFUNCTION *blend=info->pblend;
    if ((flags&ULW_ALPHA) && blend && (blend->BlendOp!=AC_SRC_OVER || blend->BlendFlags ||
                                      (blend->AlphaFormat&~AC_SRC_ALPHA))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    RECT rect;
    if (!GetWindowRect(hwnd,&rect)) return FALSE;
    POINT dst=info->pptDst ? *info->pptDst : (POINT){rect.left,rect.top};
    SIZE size=info->psize ? *info->psize : (SIZE){rect.right-rect.left,rect.bottom-rect.top};
    if (size.cx<=0 || size.cy<=0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    UINT pos=SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW;
    if (dst.x==rect.left && dst.y==rect.top) pos|=SWP_NOMOVE;
    if (size.cx==rect.right-rect.left && size.cy==rect.bottom-rect.top) pos|=SWP_NOSIZE;
    else if (flags&ULW_EX_NORESIZE) {
        SetLastError(ERROR_INCORRECT_SIZE);
        return FALSE;
    }
    if ((pos&(SWP_NOMOVE|SWP_NOSIZE))!=(SWP_NOMOVE|SWP_NOSIZE)) {
        if (!SetWindowPos(hwnd,NULL,dst.x,dst.y,size.cx,size.cy,pos) ||
            !GuiRequest(hwnd,GUI_CLIENT_RECT,0,state)) return FALSE;
    }
    if (!info->hdcSrc) return TRUE;
    /* A framed window can expose a smaller client raster than its outer
     * size. Only copy the portion backed by the browser display DC. */
    size=(SIZE){state[0],state[1]};
    POINT source=info->pptSrc ? *info->pptSrc : (POINT){0,0};
    RECT area=info->prcDirty ? *info->prcDirty : (RECT){0,0,size.cx,size.cy};
    HDC dc=ExecuteBorrowWindowDC(hwnd);
    if (!dc) return FALSE;
    BOOL ok=ExecuteLayeredWindowPixels(dc,info->hdcSrc,&size,&source,&area,info->crKey,blend,flags);
    if (ok) SurfacePresent(hwnd,DisplayBits(dc),(SIZE_T)size.cx*size.cy*4);
    ExecuteReturnWindowDC(hwnd,dc);
    if (!ok) SetLastError(ERROR_INVALID_PARAMETER);
    return ok;
}

BOOL WINAPI UpdateLayeredWindow(HWND hwnd,HDC dst,POINT *position,SIZE *size,
                                HDC src,POINT *origin,COLORREF key,BLENDFUNCTION *blend,DWORD flags)
{
    const UPDATELAYEREDWINDOWINFO info={sizeof(info),dst,position,size,src,origin,key,blend,flags,NULL};
    return UpdateLayeredWindowIndirect(hwnd,&info);
}
