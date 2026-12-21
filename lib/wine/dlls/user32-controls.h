/* Unicode child controls. Message and painting rules adapted from Wine
 * dlls/user32/static.c. SPDX-License-Identifier: LGPL-2.1-or-later */
static void control_command(HWND hwnd, UINT code)
{
    SendMessageW(GetParent(hwnd),WM_COMMAND,MAKEWPARAM(GetDlgCtrlID(hwnd),code),(LPARAM)hwnd);
}

/* Read the stored caption directly. Asking the control for its own text
 * would re-enter a subclass while painting. */
static WCHAR *control_caption(HWND hwnd, BOOL literal, int *count, int *mnemonic)
{
    LRESULT size=DefWindowProcW(hwnd,WM_GETTEXTLENGTH,0,0);
    if (size<=0 || size>=INT_MAX) return NULL;
    WCHAR *text=HeapAlloc(GetProcessHeap(),0,(size+1)*sizeof(*text));
    if (!text) return NULL;
    int length=DefWindowProcW(hwnd,WM_GETTEXT,size+1,(LPARAM)text);
    *mnemonic=-1;
    int out=0;
    for (int i=0;i<length;i++) {
        if (!literal && text[i]=='&') {
            if (++i==length) break;
            if (text[i]!='&') *mnemonic=out;
        }
        text[out++]=text[i];
    }
    text[out]=0;
    *count=out;
    return text;
}

static void control_draw_caption(HWND hwnd, HDC dc, RECT rect, UINT flags)
{
    TEXTMETRICW tm;
    int width=rect.right-rect.left;
    if (width<=0 || rect.bottom<=rect.top || !GetTextMetricsW(dc,&tm) || tm.tmHeight<=0) return;
    int count, mnemonic;
    WCHAR *text=control_caption(hwnd,flags&DT_NOPREFIX,&count,&mnemonic);
    if (!text) return;
    int y=rect.top;
    if (flags&DT_VCENTER) y+=(rect.bottom-y-tm.tmHeight)/2;
    for (int start=0;start<count && y<rect.bottom;y+=tm.tmHeight) {
        int end=start;
        while (end<count && text[end]!='\r' && text[end]!='\n') end++;
        int next=end;
        if (next<count) {
            if (text[next++]=='\r' && next<count && text[next]=='\n') next++;
        }
        SIZE size;
        int fit;
        if (end>start && GetTextExtentExPointW(dc,text+start,end-start,width,&fit,NULL,&size)) {
            if ((flags&DT_WORDBREAK) && fit<end-start) {
                int line=start+max(1,fit);
                while (line>start && text[line]!=' ') line--;
                if (line==start) line=start+max(1,fit);
                next=line;
                while (next<end && text[next]==' ') next++;
                end=line;
                if (!GetTextExtentPoint32W(dc,text+start,end-start,&size)) break;
            }
            int x=rect.left;
            if (flags&DT_CENTER) x+=(width-size.cx)/2;
            else if (flags&DT_RIGHT) x+=width-size.cx;
            ExtTextOutW(dc,x,y,ETO_CLIPPED,&rect,text+start,end-start,NULL);
            if (!(flags&DT_HIDEPREFIX) && mnemonic>=start && mnemonic<end) {
                SIZE prefix={0},letter;
                if ((mnemonic==start || GetTextExtentPoint32W(dc,text+start,mnemonic-start,&prefix)) &&
                    GetTextExtentPoint32W(dc,text+mnemonic,1,&letter)) {
                    int line=y+tm.tmAscent+1;
                    RECT underline={x+prefix.cx,line,x+prefix.cx+letter.cx,line+1};
                    HBRUSH brush=CreateSolidBrush(GetTextColor(dc));
                    if (brush) {
                        FillRect(dc,&underline,brush);
                        DeleteObject(brush);
                    }
                }
            }
        }
        if (flags&DT_SINGLELINE) break;
        start=next;
    }
    HeapFree(GetProcessHeap(),0,text);
}

static BOOL static_text_style(UINT type)
{
    return type<=SS_RIGHT || type==SS_SIMPLE || type==SS_LEFTNOWORDWRAP;
}

static void static_paint(HWND hwnd, HDC dc, DWORD style)
{
    RECT rect;
    if (!GetClientRect(hwnd,&rect)) return;
    int saved=SaveDC(dc);
    if (!saved) return;
    IntersectClipRect(dc,0,0,rect.right,rect.bottom);
    HFONT font=(HFONT)GetWindowLongPtrW(hwnd,0);
    SelectObject(dc,font ? font : GetStockObject(SYSTEM_FONT));
    SetTextColor(dc,GetSysColor((style&WS_DISABLED) ? COLOR_GRAYTEXT : COLOR_WINDOWTEXT));
    SetBkColor(dc,GetSysColor(COLOR_BTNFACE));
    SetBkMode(dc,TRANSPARENT);
    HWND parent=GetParent(hwnd);
    HBRUSH brush=(HBRUSH)SendMessageW(parent,WM_CTLCOLORSTATIC,(WPARAM)dc,(LPARAM)hwnd);
    if (!brush) brush=GetSysColorBrush(COLOR_BTNFACE);
    UINT type=style&SS_TYPEMASK;
    if (!IsWindow(hwnd)) goto done;
    if (static_text_style(type)) {
        if (type!=SS_SIMPLE) FillRect(dc,&rect,brush);
        UINT flags=type==SS_CENTER ? DT_CENTER : type==SS_RIGHT ? DT_RIGHT : DT_LEFT;
        if (GetWindowLongW(hwnd,GWL_EXSTYLE)&WS_EX_RIGHT) flags=DT_RIGHT;
        if (style&SS_NOPREFIX) flags|=DT_NOPREFIX;
        if (type==SS_SIMPLE) flags|=DT_SINGLELINE;
        else if (style&SS_CENTERIMAGE) flags|=DT_VCENTER|DT_SINGLELINE;
        else if (type!=SS_LEFTNOWORDWRAP) flags|=DT_WORDBREAK;
        control_draw_caption(hwnd,dc,rect,flags);
    } else if (type>=SS_ETCHEDHORZ && type<=SS_ETCHEDFRAME) {
        /* Wine uses EDGE_ETCHED with BF_TOP, BF_LEFT or BF_RECT. */
        RECT edge=rect;
        HBRUSH shadow=GetSysColorBrush(COLOR_3DSHADOW);
        HBRUSH light=GetSysColorBrush(COLOR_3DHIGHLIGHT);
        if (type==SS_ETCHEDFRAME) {
            FrameRect(dc,&edge,shadow);
            InflateRect(&edge,-1,-1);
            if (edge.right>edge.left && edge.bottom>edge.top) FrameRect(dc,&edge,light);
        } else {
            BOOL horizontal=type==SS_ETCHEDHORZ;
            if (horizontal) edge.bottom=edge.top+1;
            else edge.right=edge.left+1;
            FillRect(dc,&edge,shadow);
            OffsetRect(&edge,!horizontal,horizontal);
            FillRect(dc,&edge,light);
        }
    } else if (type==SS_OWNERDRAW) {
        DRAWITEMSTRUCT draw={.CtlType=ODT_STATIC,.CtlID=GetDlgCtrlID(hwnd),.itemAction=ODA_DRAWENTIRE,
            .itemState=(style&WS_DISABLED) ? ODS_DISABLED : 0,.hwndItem=hwnd,.hDC=dc,.rcItem=rect};
        SendMessageW(parent,WM_DRAWITEM,draw.CtlID,(LPARAM)&draw);
    } else {
        static const int colors[]={COLOR_3DDKSHADOW,COLOR_3DSHADOW,COLOR_3DHIGHLIGHT};
        if (type>=SS_BLACKRECT && type<=SS_WHITERECT)
            FillRect(dc,&rect,GetSysColorBrush(colors[type-SS_BLACKRECT]));
        else if (type>=SS_BLACKFRAME && type<=SS_WHITEFRAME)
            FrameRect(dc,&rect,GetSysColorBrush(colors[type-SS_BLACKFRAME]));
    }
done:
    RestoreDC(dc,saved);
}

static LRESULT CALLBACK static_control_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
    UINT type=style&SS_TYPEMASK;
    switch (msg) {
    case WM_NCCREATE:
        if (!static_text_style(type) && type!=SS_OWNERDRAW && !(type>=SS_BLACKRECT && type<=SS_WHITEFRAME) &&
            !(type>=SS_ETCHEDHORZ && type<=SS_ETCHEDFRAME)) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return FALSE;
        }
        break;
    case WM_GETDLGCODE: return DLGC_STATIC;
    case WM_NCHITTEST: return style&SS_NOTIFY ? HTCLIENT : HTTRANSPARENT;
    case WM_ERASEBKGND: return TRUE;
    case WM_GETFONT: return GetWindowLongPtrW(hwnd,0);
    case WM_SETFONT:
        if (static_text_style(type)) {
            SetWindowLongPtrW(hwnd,0,(LONG_PTR)wp);
            if (LOWORD(lp)) InvalidateRect(hwnd,NULL,TRUE);
        }
        return 0;
    case WM_SETTEXT: {
        if (!static_text_style(type)) return FALSE;
        LRESULT result=DefWindowProcW(hwnd,msg,wp,lp);
        if (result) InvalidateRect(hwnd,NULL,FALSE);
        return result;
    }
    case WM_ENABLE:
        InvalidateRect(hwnd,NULL,FALSE);
        if (style&SS_NOTIFY) control_command(hwnd,wp ? STN_ENABLE : STN_DISABLE);
        return 0;
    case WM_SYSCOLORCHANGE:
        InvalidateRect(hwnd,NULL,FALSE);
        return 0;
    case WM_LBUTTONDOWN: case WM_NCLBUTTONDOWN:
    case WM_LBUTTONDBLCLK: case WM_NCLBUTTONDBLCLK:
        if (style&SS_NOTIFY)
            control_command(hwnd,msg==WM_LBUTTONDOWN || msg==WM_NCLBUTTONDOWN ? STN_CLICKED : STN_DBLCLK);
        return 0;
    case WM_PAINT: case WM_PRINTCLIENT: {
        PAINTSTRUCT ps;
        HDC dc=wp ? (HDC)wp : BeginPaint(hwnd,&ps);
        if (dc) {
            static_paint(hwnd,dc,style);
            if (!wp) EndPaint(hwnd,&ps);
        }
        return 0;
    }
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

#include "user32-theme.h"
#include "user32-button.h"
#ifdef _WIN64
#include "user32-combo.h"
#include "user32-scroll-control.h"
#endif

static LPCWSTR production_control_class(LPCWSTR name)
{
    static CRITICAL_SECTION lock={.LockCount=-1};
    static struct {
        LPCWSTR name;
        WNDPROC proc;
        int extra;
        ATOM atom;
    } controls[]={
        {L"Static",static_control_proc,sizeof(LONG_PTR)},
        {L"Button",button_control_proc,2*sizeof(LONG_PTR)},
#ifdef _WIN64
        {L"ComboBox",combo_control_proc,0},
        {L"ScrollBar",scroll_control_proc,0},
#endif
    };
    if (IS_INTRESOURCE(name)) return name;
    for (UINT i=0;i<ARRAYSIZE(controls);i++) {
        if (CompareStringOrdinal(name,-1,controls[i].name,-1,TRUE)!=CSTR_EQUAL) continue;
        EnterCriticalSection(&lock);
        if (!controls[i].atom) {
            const WNDCLASSEXW info={.cbSize=sizeof(info),.style=CS_DBLCLKS|CS_PARENTDC|CS_GLOBALCLASS,
                .cbWndExtra=controls[i].extra,.lpfnWndProc=controls[i].proc,
                .hInstance=GetModuleHandleW(L"user32.dll"),.lpszClassName=controls[i].name};
            controls[i].atom=register_class_ex_w(&info);
        }
        ATOM result=controls[i].atom;
        LeaveCriticalSection(&lock);
        return result ? MAKEINTRESOURCEW(result) : name;
    }
    return production_edit_class(name);
}
