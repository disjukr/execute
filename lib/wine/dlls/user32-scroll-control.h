/* Standalone scroll bars use the same range rules as non-client bars but
 * deliver tracking messages to the parent of the control. Adapted from
 * Wine win32u/scroll.c. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../scroll-range.h"

static const WCHAR scroll_property[]=L"Execute.ScrollBar";
struct scroll_control {
    struct guest_scrollbar range;
    BOOL vertical;
    int part,grab,track;
};

struct scroll_layout {
    int across,length,arrow,thumb,start,travel;
};

static struct scroll_layout scroll_geometry(HWND hwnd,const struct scroll_control *c)
{
    RECT rect={0};
    GetClientRect(hwnd,&rect);
    int length=c->vertical ? rect.bottom : rect.right;
    int across=c->vertical ? rect.right : rect.bottom;
    int arrow=min(across,length/2);
    int track=length-arrow*2;
    const struct guest_scrollbar *s=&c->range;
    int last=scrollbar_last_pos(s);
    int thumb=track;
    if (last>s->min) {
        LONGLONG count=(LONGLONG)s->max-s->min+1;
        int proportion=(LONGLONG)track*s->page/count;
        thumb=min(track,s->page ? max(8,proportion) : across);
    }
    int travel=track-thumb;
    int pos=c->part==SB_THUMBTRACK ? c->track : s->pos;
    int offset=travel && last>s->min ? MulDiv(pos-s->min,travel,last-s->min) : 0;
    return (struct scroll_layout){across,length,arrow,thumb,arrow+offset,travel};
}

static RECT scroll_rect(BOOL vertical,int start,int end,int across)
{
    return vertical ? (RECT){0,start,across,end} : (RECT){start,0,end,across};
}

static void scroll_paint(HWND hwnd,HDC dc,const struct scroll_control *c)
{
    const struct scroll_layout g=scroll_geometry(hwnd,c);
    RECT rect=scroll_rect(c->vertical,0,g.length,g.across);
    FillRect(dc,&rect,GetSysColorBrush(COLOR_SCROLLBAR));
    HBRUSH face=GetSysColorBrush(COLOR_BTNFACE);
    for (int end=0;end<=1;end++) {
        int start=end ? g.length-g.arrow : 0;
        RECT part=scroll_rect(c->vertical,start,start+g.arrow,g.across);
        FillRect(dc,&part,face);
        control_bevel(dc,part,c->part==end);
        BOOL disabled=!IsWindowEnabled(hwnd) || !g.travel || (c->range.disabled&(1<<end));
        HBRUSH ink=GetSysColorBrush(disabled ? COLOR_GRAYTEXT : COLOR_BTNTEXT);
        int mid=start+g.arrow/2;
        for (int i=0;i<4 && g.arrow>=8 && g.across>=8;i++) {
            int p=mid+(end ? 1-i : i-2);
            int a=g.across/2;
            RECT line=c->vertical ? (RECT){a-i,p,a+i+1,p+1} : (RECT){p,a-i,p+1,a+i+1};
            FillRect(dc,&line,ink);
        }
    }
    if (g.travel && IsWindowEnabled(hwnd) && c->range.disabled!=ESB_DISABLE_BOTH) {
        RECT thumb=scroll_rect(c->vertical,g.start,g.start+g.thumb,g.across);
        FillRect(dc,&thumb,face);
        control_bevel(dc,thumb,FALSE);
        if (GetFocus()==hwnd) {
            InflateRect(&thumb,-2,-2);
            DrawFocusRect(dc,&thumb);
        }
    }
}

static void scroll_notify(HWND hwnd,BOOL vertical,UINT code,int pos)
{
    SendMessageW(GetParent(hwnd),vertical ? WM_VSCROLL : WM_HSCROLL,MAKEWPARAM(code,pos),(LPARAM)hwnd);
}

static BOOL scroll_info_valid(const SCROLLINFO *info)
{
    if (!info || (info->cbSize!=sizeof(*info) && info->cbSize!=sizeof(*info)-sizeof(info->nTrackPos)) ||
        !(info->fMask&SIF_ALL) || (info->fMask&~(SIF_ALL|SIF_DISABLENOSCROLL|SIF_RETURNPREV))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return TRUE;
}

static LRESULT scroll_apply(HWND hwnd,struct scroll_control *c,const SCROLLINFO *info,BOOL redraw)
{
    if (!scroll_info_valid(info)) return 0;
    struct guest_scrollbar *s=&c->range;
    int old=s->pos;
    UINT mask=info->fMask;
    update_scroll_range(s,mask,mask&SIF_RANGE ? info->nMin : 0,mask&SIF_RANGE ? info->nMax : 0,
        mask&SIF_PAGE ? info->nPage : 0,mask&SIF_POS ? info->nPos : 0);
    if (c->part==SB_THUMBTRACK) c->track=max(s->min,min(c->track,scrollbar_last_pos(s)));
    int result=mask&SIF_RETURNPREV ? old : s->pos;
    if (redraw) InvalidateRect(hwnd,NULL,FALSE);
    if (mask&(SIF_RANGE|SIF_PAGE|SIF_DISABLENOSCROLL)) {
        BOOL enabled=scrollbar_last_pos(s)>s->min;
        if (enabled || (mask&SIF_DISABLENOSCROLL)) {
            s->disabled=enabled ? ESB_ENABLE_BOTH : ESB_DISABLE_BOTH;
            if (IsWindowEnabled(hwnd)!=enabled) EnableWindow(hwnd,enabled);
        }
    }
    return result;
}

static LRESULT CALLBACK scroll_control_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_NCCREATE) {
        DWORD style=((CREATESTRUCTW *)lp)->style;
        if (style&(SBS_SIZEBOX|SBS_SIZEGRIP)) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
        return TRUE;
    }
    if (msg==WM_CREATE) {
        struct scroll_control *c=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*c));
        if (!c) return -1;
        c->range.max=100;
        c->part=-1;
        c->vertical=!!(((CREATESTRUCTW *)lp)->style&SBS_VERT);
        if (SetPropW(hwnd,scroll_property,c)) return 0;
        HeapFree(GetProcessHeap(),0,c);
        return -1;
    }
    struct scroll_control *c=GetPropW(hwnd,scroll_property);
    if (!c) return DefWindowProcW(hwnd,msg,wp,lp);
    struct guest_scrollbar *s=&c->range;
    BOOL vertical=c->vertical;
    int pos=vertical ? (short)HIWORD(lp) : (short)LOWORD(lp);
    switch (msg) {
    case WM_NCDESTROY:
        RemovePropW(hwnd,scroll_property);
        HeapFree(GetProcessHeap(),0,c);
        break;
    case WM_GETDLGCODE: return DLGC_WANTARROWS;
    case SBM_GETSCROLLINFO: {
        SCROLLINFO *info=(void *)lp;
        if (!scroll_info_valid(info)) return FALSE;
        if (info->fMask&SIF_RANGE) { info->nMin=s->min; info->nMax=s->max; }
        if (info->fMask&SIF_PAGE) info->nPage=s->page;
        if (info->fMask&SIF_POS) info->nPos=s->pos;
        if ((info->fMask&SIF_TRACKPOS) && info->cbSize==sizeof(*info))
            info->nTrackPos=c->part==SB_THUMBTRACK ? c->track : s->pos;
        return TRUE;
    }
    case SBM_SETSCROLLINFO: return scroll_apply(hwnd,c,(const SCROLLINFO *)lp,wp);
    case SBM_GETPOS: return s->pos;
    case SBM_SETPOS: {
        SCROLLINFO info={.cbSize=sizeof(info),.fMask=SIF_POS|SIF_RETURNPREV,.nPos=wp};
        return scroll_apply(hwnd,c,&info,lp);
    }
    case SBM_GETRANGE:
        if (wp) *(int *)wp=s->min;
        if (lp) *(int *)lp=s->max;
        return TRUE;
    case SBM_SETRANGE: case SBM_SETRANGEREDRAW: {
        SCROLLINFO info={.cbSize=sizeof(info),.fMask=SIF_RANGE,.nMin=wp,.nMax=lp};
        int old=s->pos;
        return scroll_apply(hwnd,c,&info,msg==SBM_SETRANGEREDRAW)==old ? 0 : old;
    }
    case SBM_ENABLE_ARROWS: {
        UINT disabled=wp&ESB_DISABLE_BOTH;
        if (s->disabled==disabled) return FALSE;
        s->disabled=disabled;
        InvalidateRect(hwnd,NULL,FALSE);
        EnableWindow(hwnd,disabled!=ESB_DISABLE_BOTH);
        return TRUE;
    }
    case WM_ENABLE:
        if (!wp) s->disabled=ESB_DISABLE_BOTH;
        else if (s->disabled==ESB_DISABLE_BOTH) s->disabled=ESB_ENABLE_BOTH;
        InvalidateRect(hwnd,NULL,FALSE);
        return 0;
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT: case WM_PRINTCLIENT: {
        PAINTSTRUCT ps;
        HDC dc=wp ? (HDC)wp : BeginPaint(hwnd,&ps);
        if (dc) {
            if (GetPropW(hwnd,scroll_property)==c) scroll_paint(hwnd,dc,c);
            if (!wp) EndPaint(hwnd,&ps);
        }
        return 0;
    }
    case WM_SETFOCUS: case WM_KILLFOCUS:
        InvalidateRect(hwnd,NULL,FALSE);
        return 0;
    case WM_KEYDOWN: case WM_KEYUP: {
        int code;
        switch (wp) {
        case VK_HOME: code=SB_TOP; break;
        case VK_END: code=SB_BOTTOM; break;
        case VK_UP: case VK_LEFT: code=SB_LINEUP; break;
        case VK_DOWN: case VK_RIGHT: code=SB_LINEDOWN; break;
        case VK_PRIOR: code=SB_PAGEUP; break;
        case VK_NEXT: code=SB_PAGEDOWN; break;
        default: return DefWindowProcW(hwnd,msg,wp,lp);
        }
        scroll_notify(hwnd,vertical,msg==WM_KEYUP ? SB_ENDSCROLL : code,0);
        return 0;
    }
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        const struct scroll_layout g=scroll_geometry(hwnd,c);
        if (!g.travel || !IsWindowEnabled(hwnd)) return 0;
        int part=pos<g.arrow ? SB_LINEUP : pos>=g.length-g.arrow ? SB_LINEDOWN :
            pos<g.start ? SB_PAGEUP : pos>=g.start+g.thumb ? SB_PAGEDOWN : SB_THUMBTRACK;
        if (part==SB_THUMBTRACK ? s->disabled==ESB_DISABLE_BOTH : s->disabled&(1<<(part&1))) return 0;
        c->part=part;
        c->grab=pos-g.start;
        c->track=s->pos;
        if (GetWindowLongW(hwnd,GWL_STYLE)&WS_TABSTOP) SetFocus(hwnd);
        if (GetPropW(hwnd,scroll_property)!=c) return 0;
        SetCapture(hwnd);
        if (GetPropW(hwnd,scroll_property)!=c) return 0;
        InvalidateRect(hwnd,NULL,FALSE);
        if (part!=SB_THUMBTRACK) SetTimer(hwnd,1,300,NULL);
        scroll_notify(hwnd,vertical,part,part==SB_THUMBTRACK ? c->track : 0);
        return 0;
    }
    case WM_TIMER:
        if (wp==1 && c->part>=0 && c->part!=SB_THUMBTRACK && GetCapture()==hwnd) {
            SetTimer(hwnd,1,50,NULL);
            scroll_notify(hwnd,vertical,c->part,0);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (c->part==SB_THUMBTRACK && GetCapture()==hwnd) {
            const struct scroll_layout g=scroll_geometry(hwnd,c);
            if (g.travel) {
                int px=max(0,min(g.travel,pos-g.arrow-c->grab));
                int track=s->min+MulDiv(px,scrollbar_last_pos(s)-s->min,g.travel);
                if (track!=c->track) {
                    c->track=track;
                    InvalidateRect(hwnd,NULL,FALSE);
                    scroll_notify(hwnd,vertical,SB_THUMBTRACK,track);
                }
            }
        }
        return 0;
    case WM_LBUTTONUP: case WM_CAPTURECHANGED:
        if (c->part>=0) {
            int part=c->part,track=c->track;
            c->part=-1;
            if (part!=SB_THUMBTRACK) KillTimer(hwnd,1);
            if (msg==WM_LBUTTONUP && GetCapture()==hwnd) ReleaseCapture();
            if (part==SB_THUMBTRACK && msg==WM_LBUTTONUP) scroll_notify(hwnd,vertical,SB_THUMBPOSITION,track);
            if (IsWindow(hwnd)) {
                InvalidateRect(hwnd,NULL,FALSE);
                scroll_notify(hwnd,vertical,SB_ENDSCROLL,0);
            }
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
