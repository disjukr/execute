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
    const DWORD status=GuiRequest(hwnd,GUI_SCROLL_STATE,write ? SCROLL_STATE_SET : SCROLL_STATE_GET,args);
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
#ifdef _WIN64
    if (bar==SB_CTL) return SendMessageW(hwnd,SBM_GETSCROLLINFO,0,(LPARAM)info);
#endif
    return request_scroll_state(hwnd,bar,info,FALSE,FALSE,NULL);
}

INT WINAPI SetScrollInfo(HWND hwnd,INT bar,const SCROLLINFO *info,BOOL redraw)
{
#ifdef _WIN64
    if (bar==SB_CTL) return SendMessageW(hwnd,SBM_SETSCROLLINFO,redraw,(LPARAM)info);
#endif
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

BOOL WINAPI SetScrollRange(HWND hwnd,INT bar,INT min,INT max,BOOL redraw)
{
    const SCROLLINFO info={.cbSize=sizeof(info),.fMask=SIF_RANGE,.nMin=min,.nMax=max};
    SetScrollInfo(hwnd,bar,&info,redraw);
    return TRUE;
}

BOOL WINAPI GetScrollRange(HWND hwnd,INT bar,INT *min,INT *max)
{
    if (bar==SB_CTL) {
        SendMessageW(hwnd,SBM_GETRANGE,(WPARAM)min,(LPARAM)max);
        return TRUE;
    }
    SCROLLINFO info={.cbSize=sizeof(info),.fMask=SIF_RANGE};
    GetScrollInfo(hwnd,bar,&info);
    if (min) *min=info.nMin;
    if (max) *max=info.nMax;
    return TRUE;
}

static BOOL control_window_scrollbars(HWND hwnd,UINT bar,unsigned action,unsigned value)
{
    if (bar!=SB_HORZ && bar!=SB_VERT && bar!=SB_BOTH) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if ((UINT_PTR)hwnd>UINT32_MAX) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    unsigned args[7]={bar,value};
    const DWORD status=GuiRequest(hwnd,GUI_SCROLL_STATE,action,args);
    if (!status) return action==SCROLL_STATE_SHOW || args[0];
    SetLastError(status);
    return FALSE;
}

BOOL WINAPI ShowScrollBar(HWND hwnd,INT bar,BOOL show)
{
#ifdef _WIN64
    if (bar==SB_CTL) {
        ShowWindow(hwnd,show ? SW_SHOWNA : SW_HIDE);
        return TRUE;
    }
#endif
    return control_window_scrollbars(hwnd,bar,SCROLL_STATE_SHOW,!!show);
}

BOOL WINAPI EnableScrollBar(HWND hwnd,UINT bar,UINT flags)
{
#ifdef _WIN64
    if (bar==SB_CTL) return SendMessageW(hwnd,SBM_ENABLE_ARROWS,flags,0);
#endif
    return control_window_scrollbars(hwnd,bar,SCROLL_STATE_ENABLE,flags&ESB_DISABLE_BOTH);
}
