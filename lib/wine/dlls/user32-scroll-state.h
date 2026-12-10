/* Public wrappers for Wine win32u/scroll.c's window-bar state.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define SIF_RETURNPREV 0x1000

static BOOL request_scroll_state(HWND hwnd,INT bar,SCROLLINFO *info,BOOL write,BOOL redraw,INT *result)
{
    if (!info || (info->cbSize!=sizeof(*info) && info->cbSize!=sizeof(*info)-sizeof(info->nTrackPos)) ||
        !(info->fMask&SIF_ALL) || (info->fMask&~(SIF_ALL|SIF_DISABLENOSCROLL|SIF_RETURNPREV))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (bar!=SB_HORZ && bar!=SB_VERT) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if ((UINT_PTR)hwnd>UINT32_MAX) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    unsigned args[]={bar,info->fMask,0,0,0,0,!!redraw};
    if (write) {
        if (info->fMask&SIF_RANGE) { args[2]=info->nMin; args[3]=info->nMax; }
        if (info->fMask&SIF_PAGE) args[4]=info->nPage;
        if (info->fMask&SIF_POS) args[5]=info->nPos;
    }
    const DWORD status=GuiRequest(hwnd,GUI_SCROLL_STATE,write,args);
    if (status) {
        SetLastError(status);
        return FALSE;
    }
    if (write) *result=args[0];
    else {
        if (info->fMask&SIF_RANGE) { info->nMin=args[0]; info->nMax=args[1]; }
        if (info->fMask&SIF_PAGE) info->nPage=args[2];
        if (info->fMask&SIF_POS) info->nPos=args[3];
        if ((info->fMask&SIF_TRACKPOS) && info->cbSize==sizeof(*info)) info->nTrackPos=args[3];
    }
    return TRUE;
}

BOOL WINAPI GetScrollInfo(HWND hwnd,INT bar,SCROLLINFO *info)
{
    return request_scroll_state(hwnd,bar,info,FALSE,FALSE,NULL);
}

INT WINAPI SetScrollInfo(HWND hwnd,INT bar,const SCROLLINFO *info,BOOL redraw)
{
    INT result=0;
    request_scroll_state(hwnd,bar,(SCROLLINFO *)info,TRUE,redraw,&result);
    return result;
}

INT WINAPI GetScrollPos(HWND hwnd,INT bar)
{
    SCROLLINFO info={.cbSize=sizeof(info),.fMask=SIF_POS};
    return GetScrollInfo(hwnd,bar,&info) ? info.nPos : 0;
}

INT WINAPI SetScrollPos(HWND hwnd,INT bar,INT position,BOOL redraw)
{
    const SCROLLINFO info={.cbSize=sizeof(info),.fMask=SIF_POS|SIF_RETURNPREV,.nPos=position};
    return SetScrollInfo(hwnd,bar,&info,redraw);
}
