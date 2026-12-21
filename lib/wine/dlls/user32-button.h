/* Unicode push buttons, radio buttons, check boxes and owner-drawn buttons. Messages follow
 * Wine dlls/user32/button.c. SPDX-License-Identifier: LGPL-2.1-or-later */
enum {
    BUTTON_FONT=0, BUTTON_STATE=sizeof(LONG_PTR),
    BUTTON_PRESSED=0x20, BUTTON_MOUSE=0x40, BUTTON_HOT=0x200,
    BUTTON_VERSIONED=0x10000
};

static BOOL button_radio_type(UINT type)
{
    return type==BS_RADIOBUTTON || type==BS_AUTORADIOBUTTON;
}

/* Wine's BUTTON_CheckAutoRadioButton limits automatic changes to this
 * dialog group. Manual BM_SETCHECK still affects only its own control. */
static void button_select_radio(HWND hwnd)
{
    HWND parent=GetParent(hwnd),sibling=hwnd,first=NULL;
    do {
        if (SendMessageW(sibling,WM_GETDLGCODE,0,0)==(DLGC_BUTTON|DLGC_RADIOBUTTON))
            SendMessageW(sibling,BM_SETCHECK,sibling==hwnd,0);
        if (!IsWindow(hwnd) || !IsWindow(sibling)) break;
        sibling=GetNextDlgGroupItem(parent,sibling,FALSE);
        /* BM_CLICK may also be sent to a hidden control, which the
         * dialog iterator will skip when wrapping around the group. */
        if (sibling==first) break;
        if (!first) first=sibling;
    } while (sibling && sibling!=hwnd);
}

static void button_radio_disc(HDC dc,RECT box,int color)
{
    int diameter=box.right-box.left;
    for (int y=0;y<diameter;y++) {
        int dy=diameter-1-2*y,offset=0;
        while (offset<diameter/2) {
            int dx=diameter-1-2*offset;
            if (dx*dx+dy*dy<=diameter*diameter) break;
            ++offset;
        }
        RECT line={box.left+offset,box.top+y,box.right-offset,box.top+y+1};
        FillRect(dc,&line,GetSysColorBrush(color));
    }
}

static BOOL button_check_type(UINT type)
{
    return button_radio_type(type) || type==BS_CHECKBOX || type==BS_AUTOCHECKBOX ||
           type==BS_3STATE || type==BS_AUTO3STATE;
}

static BOOL button_supports_type(UINT type)
{
    return type==BS_PUSHBUTTON || type==BS_DEFPUSHBUTTON || type==BS_OWNERDRAW || button_check_type(type);
}

static void button_change_state(HWND hwnd, UINT mask, UINT bits)
{
    UINT state=GetWindowLongW(hwnd,BUTTON_STATE);
    UINT next=(state&~mask)|bits;
    if (state!=next) {
        SetWindowLongW(hwnd,BUTTON_STATE,next);
        InvalidateRect(hwnd,NULL,FALSE);
    }
}

static void control_bevel(HDC dc,RECT rect,BOOL down)
{
    HBRUSH light=GetSysColorBrush(down ? COLOR_3DSHADOW : COLOR_3DHIGHLIGHT);
    HBRUSH dark=GetSysColorBrush(down ? COLOR_3DHIGHLIGHT : COLOR_3DSHADOW);
    RECT top={rect.left,rect.top,rect.right,rect.top+1};
    RECT left={rect.left,rect.top,rect.left+1,rect.bottom};
    RECT bottom={rect.left,rect.bottom-1,rect.right,rect.bottom};
    RECT right={rect.right-1,rect.top,rect.right,rect.bottom};
    FillRect(dc,&top,light);
    FillRect(dc,&left,light);
    FillRect(dc,&bottom,dark);
    FillRect(dc,&right,dark);
}

static void button_paint(HWND hwnd, HDC dc, DWORD style)
{
    RECT rect;
    if (!GetClientRect(hwnd,&rect)) return;
    int saved=SaveDC(dc);
    if (!saved) return;
    UINT type=style&BS_TYPEMASK;
    UINT state=GetWindowLongW(hwnd,BUTTON_STATE);
    BOOL check=button_check_type(type) && !(style&BS_PUSHLIKE);
    BOOL pressed=(state&BST_PUSHED) || (!check && (state&3));
    HFONT font=(HFONT)GetWindowLongPtrW(hwnd,BUTTON_FONT);
    IntersectClipRect(dc,0,0,rect.right,rect.bottom);
    SelectObject(dc,font ? font : GetStockObject(SYSTEM_FONT));
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,GetSysColor(style&WS_DISABLED ? COLOR_GRAYTEXT : COLOR_BTNTEXT));
    SetBkColor(dc,GetSysColor(COLOR_BTNFACE));
    HWND parent=GetParent(hwnd);
    HBRUSH brush=(HBRUSH)SendMessageW(parent,check ? WM_CTLCOLORSTATIC : WM_CTLCOLORBTN,(WPARAM)dc,(LPARAM)hwnd);
    if (!IsWindow(hwnd)) goto done;
    if (type==BS_OWNERDRAW) {
        DRAWITEMSTRUCT draw={.CtlType=ODT_BUTTON,.CtlID=GetDlgCtrlID(hwnd),.itemAction=ODA_DRAWENTIRE,
            .itemState=((style&WS_DISABLED) ? ODS_DISABLED : 0) | (pressed ? ODS_SELECTED : 0) |
                       ((state&BST_FOCUS) ? ODS_FOCUS : 0),.hwndItem=hwnd,.hDC=dc,.rcItem=rect};
        SendMessageW(parent,WM_DRAWITEM,draw.CtlID,(LPARAM)&draw);
        goto done;
    }
    FillRect(dc,&rect,check && brush ? brush : GetSysColorBrush(COLOR_BTNFACE));
    if (check) {
        int size=min(13,min(rect.right,rect.bottom));
        int x=style&BS_LEFTTEXT ? rect.right-size : 0;
        int y=(rect.bottom-size)/2;
        RECT box={x,y,x+size,y+size};
        int background=pressed || (style&WS_DISABLED) ? COLOR_BTNFACE : COLOR_WINDOW;
        if (button_radio_type(type)) {
            button_radio_disc(dc,box,COLOR_3DDKSHADOW);
            InflateRect(&box,-1,-1);
            button_radio_disc(dc,box,background);
            if (size>=8 && (state&BST_CHECKED)) {
                InflateRect(&box,-size/4,-size/4);
                button_radio_disc(dc,box,style&WS_DISABLED ? COLOR_GRAYTEXT : COLOR_BTNTEXT);
            }
        } else {
            FillRect(dc,&box,GetSysColorBrush(background));
            control_bevel(dc,box,TRUE);
        }
        if (!button_radio_type(type) && size>=8 && (state&3)) {
            HBRUSH mark=GetSysColorBrush(style&WS_DISABLED ? COLOR_GRAYTEXT : COLOR_BTNTEXT);
            if ((state&3)==BST_INDETERMINATE) {
                RECT dash={x+2,y+size/2-1,x+size-2,y+size/2+2};
                FillRect(dc,&dash,mark);
            } else {
                for (int i=2;i<size-2;i++) {
                    int row=y+size*2/3-(i<size/3 ? size/3-i : i-size/3);
                    RECT dot={x+i,row,x+i+1,row+2};
                    FillRect(dc,&dot,mark);
                }
            }
        }
        if (style&BS_LEFTTEXT) rect.right-=size+3;
        else rect.left+=size+3;
    } else {
        int visual=style&WS_DISABLED ? PBS_DISABLED : pressed ? PBS_PRESSED :
            state&BUTTON_HOT ? PBS_HOT : type==BS_DEFPUSHBUTTON ? PBS_DEFAULTED : PBS_NORMAL;
        if (!(state&BUTTON_VERSIONED) || !control_paint_theme(hwnd,dc,BP_PUSHBUTTON,visual,&rect)) {
            if (type==BS_DEFPUSHBUTTON) {
                FrameRect(dc,&rect,GetSysColorBrush(COLOR_WINDOWFRAME));
                InflateRect(&rect,-1,-1);
            }
            control_bevel(dc,rect,pressed);
            InflateRect(&rect,-3,-3);
            if (pressed) OffsetRect(&rect,1,1);
        }
    }
    UINT flags=style&BS_MULTILINE ? DT_WORDBREAK : DT_SINGLELINE;
    UINT align=style&BS_CENTER;
    if (align==BS_RIGHT) flags|=DT_RIGHT;
    else if (align==BS_CENTER || (!align && !check)) flags|=DT_CENTER;
    if ((style&BS_VCENTER)!=BS_TOP && !(style&BS_MULTILINE)) flags|=DT_VCENTER;
    UINT ui=(UINT)SendMessageW(hwnd,WM_QUERYUISTATE,0,0);
    if (ui&UISF_HIDEACCEL) flags|=DT_HIDEPREFIX;
    control_draw_caption(hwnd,dc,rect,flags);
    if ((state&BST_FOCUS) && !(ui&UISF_HIDEFOCUS)) DrawFocusRect(dc,&rect);
done:
    RestoreDC(dc,saved);
}

static LRESULT CALLBACK button_control_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    DWORD style=GetWindowLongW(hwnd,GWL_STYLE);
    UINT type=style&BS_TYPEMASK;
    switch (msg) {
    case WM_NCCREATE:
        if (!button_supports_type(type) || (style&(BS_ICON|BS_BITMAP))) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return FALSE;
        }
        break;
    case WM_CREATE:
        if (versioned_control(L"Button")) {
            SetWindowLongW(hwnd,BUTTON_STATE,BUTTON_VERSIONED);
            control_open_theme(hwnd,L"Button");
        }
        break;
    case WM_NCDESTROY:
        if (GetWindowLongW(hwnd,BUTTON_STATE)&BUTTON_VERSIONED) control_close_theme(hwnd);
        break;
    case WM_THEMECHANGED:
        if (GetWindowLongW(hwnd,BUTTON_STATE)&BUTTON_VERSIONED) {
            control_close_theme(hwnd);
            control_open_theme(hwnd,L"Button");
            button_change_state(hwnd,BUTTON_HOT,0);
            InvalidateRect(hwnd,NULL,TRUE);
        }
        return 0;
    case WM_GETDLGCODE:
        if (button_radio_type(type)) return DLGC_BUTTON|DLGC_RADIOBUTTON;
        if (type==BS_PUSHBUTTON) return DLGC_BUTTON|DLGC_UNDEFPUSHBUTTON;
        if (type==BS_DEFPUSHBUTTON) return DLGC_BUTTON|DLGC_DEFPUSHBUTTON;
        return DLGC_BUTTON;
    case WM_GETFONT: return GetWindowLongPtrW(hwnd,BUTTON_FONT);
    case WM_SETFONT:
        SetWindowLongPtrW(hwnd,BUTTON_FONT,(LONG_PTR)wp);
        if (LOWORD(lp)) InvalidateRect(hwnd,NULL,TRUE);
        return 0;
    case WM_SETTEXT: {
        LRESULT result=DefWindowProcW(hwnd,msg,wp,lp);
        if (result) InvalidateRect(hwnd,NULL,FALSE);
        return result;
    }
    case BM_GETCHECK: return GetWindowLongW(hwnd,BUTTON_STATE)&3;
    case BM_GETSTATE: return GetWindowLongW(hwnd,BUTTON_STATE)&~BUTTON_VERSIONED;
    case BM_SETCHECK: {
        UINT limit=(type==BS_AUTO3STATE || type==BS_3STATE) ? 2 : button_check_type(type);
        if (button_radio_type(type)) SetWindowLongW(hwnd,GWL_STYLE,wp ? style|WS_TABSTOP : style&~WS_TABSTOP);
        if (IsWindow(hwnd)) button_change_state(hwnd,3,(UINT)min(wp,limit));
        return 0;
    }
    case BM_SETSTATE:
        button_change_state(hwnd,BST_PUSHED,wp ? BST_PUSHED : 0);
        return 0;
    case BM_SETSTYLE:
        if (button_supports_type(wp&BS_TYPEMASK)) {
            SetWindowLongW(hwnd,GWL_STYLE,(style&~BS_TYPEMASK)|(wp&BS_TYPEMASK));
            if (lp) InvalidateRect(hwnd,NULL,TRUE);
        }
        return 0;
    case BM_CLICK:
        SendMessageW(hwnd,WM_LBUTTONDOWN,0,0);
        if (IsWindow(hwnd)) SendMessageW(hwnd,WM_LBUTTONUP,0,0);
        return 0;
    case WM_LBUTTONDBLCLK:
        if ((style&BS_NOTIFY) || type==BS_OWNERDRAW) {
            control_command(hwnd,BN_DOUBLECLICKED);
            return 0;
        }
        /* fall through */
    case WM_LBUTTONDOWN: case WM_KEYDOWN:
        if (msg==WM_KEYDOWN && wp!=VK_SPACE) break;
        SetCapture(hwnd);
        if (!IsWindow(hwnd)) return 0;
        button_change_state(hwnd,BUTTON_PRESSED|BUTTON_MOUSE,
                            BUTTON_PRESSED|(msg==WM_KEYDOWN ? 0 : BUTTON_MOUSE));
        if (msg!=WM_KEYDOWN) SetFocus(hwnd);
        if (IsWindow(hwnd)) SendMessageW(hwnd,BM_SETSTATE,TRUE,0);
        return 0;
    case WM_MOUSEMOVE:
        if ((GetWindowLongW(hwnd,BUTTON_STATE)&(BUTTON_VERSIONED|BUTTON_HOT))==BUTTON_VERSIONED) {
            TRACKMOUSEEVENT tracking={sizeof(tracking),TME_LEAVE,hwnd,HOVER_DEFAULT};
            TrackMouseEvent(&tracking);
            button_change_state(hwnd,BUTTON_HOT,BUTTON_HOT);
        }
        if ((wp&MK_LBUTTON) && GetCapture()==hwnd) {
            RECT rect;
            POINT pt={(short)LOWORD(lp),(short)HIWORD(lp)};
            if (GetClientRect(hwnd,&rect)) SendMessageW(hwnd,BM_SETSTATE,PtInRect(&rect,pt),0);
        }
        return 0;
    case WM_MOUSELEAVE:
        button_change_state(hwnd,BUTTON_HOT,0);
        return 0;
    case WM_KEYUP: case WM_LBUTTONUP: {
        if (msg==WM_KEYUP && wp!=VK_SPACE) break;
        UINT state=GetWindowLongW(hwnd,BUTTON_STATE);
        if (!(state&BUTTON_PRESSED)) return 0;
        button_change_state(hwnd,BUTTON_PRESSED|BUTTON_MOUSE|BST_PUSHED,0);
        RECT rect;
        POINT pt={(short)LOWORD(lp),(short)HIWORD(lp)};
        BOOL click=(state&BST_PUSHED) && (msg==WM_KEYUP || (GetClientRect(hwnd,&rect) && PtInRect(&rect,pt)));
        if (click) {
            if (type==BS_AUTORADIOBUTTON) button_select_radio(hwnd);
            if (type==BS_AUTOCHECKBOX) SendMessageW(hwnd,BM_SETCHECK,!(state&BST_CHECKED),0);
            if (type==BS_AUTO3STATE) SendMessageW(hwnd,BM_SETCHECK,((state&3)+1)%3,0);
        }
        if (GetCapture()==hwnd) ReleaseCapture();
        if (click && IsWindow(hwnd)) control_command(hwnd,BN_CLICKED);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (GetWindowLongW(hwnd,BUTTON_STATE)&BUTTON_PRESSED)
            button_change_state(hwnd,BUTTON_PRESSED|BUTTON_MOUSE|BST_PUSHED,0);
        return 0;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        button_change_state(hwnd,BST_FOCUS,msg==WM_SETFOCUS ? BST_FOCUS : 0);
        if (msg==WM_KILLFOCUS && GetCapture()==hwnd) ReleaseCapture();
        if ((style&BS_NOTIFY) && IsWindow(hwnd)) control_command(hwnd,msg==WM_SETFOCUS ? BN_SETFOCUS : BN_KILLFOCUS);
        return 0;
    case WM_ERASEBKGND: return TRUE;
    case WM_ENABLE: case WM_SYSCOLORCHANGE:
        InvalidateRect(hwnd,NULL,FALSE);
        return 0;
    case WM_PRINTCLIENT: case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc=wp ? (HDC)wp : BeginPaint(hwnd,&ps);
        if (dc) {
            button_paint(hwnd,dc,style);
            if (!wp) EndPaint(hwnd,&ps);
        }
        return 0;
    }
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
