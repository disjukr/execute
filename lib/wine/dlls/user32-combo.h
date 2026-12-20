/* The editable dropdown and dropdown-list subset of Wine's Unicode combo.c and listbox.c.
 * The list retains a separate item-data word even for string items.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct combo_entry {
    WCHAR *text;
    ULONG_PTR data;
};

struct combo_state {
    HWND hwnd,owner,list,edit;
    UINT updating;
    UINT id,style,refs,serial;
    HFONT font;
    int count,capacity,current,top,hover,original;
    int height,row,drop_height,drop_width,visible;
    BOOL strings,owner_draw,dead,dropped,closing,selecting;
    struct combo_entry *entries;
};

static void combo_redraw(struct combo_state *c)
{
    if (c->dead) return;
    InvalidateRect(c->hwnd,NULL,FALSE);
    if (c->dropped && c->list) InvalidateRect(c->list,NULL,FALSE);
}

static void combo_notify(struct combo_state *c, UINT code)
{
    if (!c->dead) SendMessageW(c->owner,WM_COMMAND,MAKEWPARAM(c->id,code),(LPARAM)c->hwnd);
}

static void combo_dispose(struct combo_state *c, int index, struct combo_entry entry)
{
    if (c->owner_draw) {
        DELETEITEMSTRUCT dis={.CtlType=ODT_COMBOBOX,.CtlID=c->id,.itemID=index,
            .hwndItem=c->hwnd,.itemData=entry.data};
        SendMessageW(c->owner,WM_DELETEITEM,c->id,(LPARAM)&dis);
    }
    if (entry.text) HeapFree(GetProcessHeap(),0,entry.text);
}

static void combo_edit_text(struct combo_state *c,LPCWSTR text)
{
    if (!c->edit || c->dead) return;
    ++c->updating;
    SendMessageW(c->edit,WM_SETTEXT,0,(LPARAM)text);
    --c->updating;
    if (!c->dead && c->edit && GetFocus()==c->edit)
        SendMessageW(c->edit,EM_SETSEL,0,-1);
}

static void combo_reset(struct combo_state *c)
{
    /* Detach the array before notifying the owner, which may add new rows. */
    struct combo_entry *entries=c->entries;
    int count=c->count;
    c->entries=NULL;
    c->count=c->capacity=c->top=0;
    c->current=c->hover=c->original=-1;
    c->serial++;
    for (int i=count;i>0;i--) combo_dispose(c,i-1,entries[i-1]);
    if (entries) HeapFree(GetProcessHeap(),0,entries);
}

static int combo_compare(struct combo_state *c, int index, LPARAM item, int length)
{
    const struct combo_entry *entry=&c->entries[index];
    if (c->strings) {
        int limit=length==-1 ? -1 : min(lstrlenW(entry->text),length);
        return CompareStringOrdinal(entry->text,limit,(LPCWSTR)item,length,TRUE)-CSTR_EQUAL;
    }
    if (!(c->style&CBS_SORT)) return entry->data==(ULONG_PTR)item ? 0 : 1;
    COMPAREITEMSTRUCT cis={.CtlType=ODT_COMBOBOX,.CtlID=c->id,.hwndItem=c->hwnd,
        .itemID1=index,.itemData1=entry->data,.itemID2=(UINT)-1,.itemData2=(ULONG_PTR)item,
        .dwLocaleId=GetThreadLocale()};
    return (int)SendMessageW(c->owner,WM_COMPAREITEM,c->id,(LPARAM)&cis);
}

static int combo_find(struct combo_state *c, int after, LPARAM item, BOOL exact)
{
    if (c->strings && IS_INTRESOURCE(item)) return CB_ERR;
    int length=(!exact && c->strings) ? lstrlenW((LPCWSTR)item) : -1;
    int index=(after>=0 && after<c->count) ? after : -1;
    UINT serial=c->serial;
    for (int i=0;i<c->count;i++) {
        if (++index==c->count) index=0;
        int cmp=combo_compare(c,index,item,length);
        if (c->dead || c->serial!=serial) return CB_ERR;
        if (!cmp) return index;
    }
    return CB_ERR;
}

static BOOL combo_reserve(struct combo_state *c,int count)
{
    if (count<=c->capacity) return TRUE;
    SIZE_T bytes=(SIZE_T)count*sizeof(*c->entries);
    struct combo_entry *entries=c->entries ?
        HeapReAlloc(GetProcessHeap(),0,c->entries,bytes) : HeapAlloc(GetProcessHeap(),0,bytes);
    if (!entries) return FALSE;
    c->entries=entries;
    c->capacity=count;
    return TRUE;
}

static int combo_insert(struct combo_state *c,int index,LPARAM item,BOOL sort)
{
    if (c->strings && IS_INTRESOURCE(item)) return CB_ERR;
    if (sort && (c->style&CBS_SORT)) {
        int lo=0,hi=c->count;
        UINT serial=c->serial;
        while (lo<hi) {
            int mid=lo+(hi-lo)/2;
            int cmp=combo_compare(c,mid,item,-1);
            if (c->dead || c->serial!=serial) return CB_ERR;
            if (cmp>0) hi=mid;
            else lo=mid+1;
        }
        index=lo;
    }
    if (index==-1) index=c->count;
    if ((UINT)index>(UINT)c->count) return CB_ERR;
    if (c->count==c->capacity && (c->count>=INT_MAX/2 ||
        !combo_reserve(c,c->count ? c->count*2 : 16))) return CB_ERRSPACE;
    struct combo_entry entry={0};
    if (c->strings) {
        LPCWSTR src=(LPCWSTR)item;
        int length=lstrlenW(src);
        entry.text=HeapAlloc(GetProcessHeap(),0,((SIZE_T)length+1)*sizeof(WCHAR));
        if (!entry.text) return CB_ERRSPACE;
        for (int i=0;i<=length;i++) entry.text[i]=src[i];
    } else entry.data=(ULONG_PTR)item;
    for (int i=c->count;i>index;i--) c->entries[i]=c->entries[i-1];
    c->entries[index]=entry;
    if (c->current>=index) c->current++;
    if (c->original>=index) c->original++;
    if (c->hover>=index) c->hover++;
    c->count++;
    c->serial++;
    if (c->dropped) combo_redraw(c);
    return index;
}

static int combo_remove(struct combo_state *c,int index)
{
    if ((UINT)index>=(UINT)c->count) return CB_ERR;
    struct combo_entry entry=c->entries[index];
    c->count--;
    for (int i=index;i<c->count;i++) c->entries[i]=c->entries[i+1];
    BOOL clear=c->current==index;
    if (clear) c->current=-1;
    else if (c->current>index) c->current--;
    if (c->original==index) c->original=-1;
    else if (c->original>index) c->original--;
    c->hover=c->current;
    c->top=min(c->top,max(0,c->count-1));
    c->serial++;
    if (clear) combo_edit_text(c,L"");
    combo_dispose(c,index,entry);
    combo_redraw(c);
    return c->count;
}

static void combo_ensure_visible(struct combo_state *c,int index)
{
    if (index<0) return;
    int visible=max(1,c->visible);
    if (index<c->top) c->top=index;
    else if (index>=c->top+visible) c->top=index-visible+1;
}

static void combo_close(struct combo_state *c,BOOL commit);

static int combo_select(struct combo_state *c,int index,BOOL notify)
{
    if (index < -1 || index>=c->count) return CB_ERR;
    BOOL changed=c->current!=index;
    c->current=c->hover=index;
    if (c->strings) combo_edit_text(c,index<0 ? L"" : c->entries[index].text);
    if (c->dead) return CB_ERR;
    if (c->dropped) combo_ensure_visible(c,index);
    combo_redraw(c);
    if (changed && notify) {
        /* A parent may release capture while updating sibling controls in
         * response to a keyboard selection. Finish the notification before
         * deciding whether the list still owns the interaction. */
        BOOL previous=c->selecting;
        c->selecting=TRUE;
        combo_notify(c,CBN_SELCHANGE);
        c->selecting=previous;
        if (!previous && !c->dead && c->dropped && !c->closing) {
            HWND capture=GetCapture();
            if (!capture) SetCapture(c->hwnd);
            else if (capture!=c->hwnd) combo_close(c,FALSE);
        }
    }
    return index;
}

static void combo_resize(struct combo_state *c)
{
    RECT rect;
    if (GetWindowRect(c->hwnd,&rect) && rect.bottom-rect.top!=c->height+6)
        SetWindowPos(c->hwnd,NULL,0,0,rect.right-rect.left,c->height+6,
            SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOZORDER);
}

static void combo_measure(struct combo_state *c)
{
    HDC dc=GetDC(c->hwnd);
    TEXTMETRICW tm;
    int height=16;
    if (dc) {
        HGDIOBJ old=SelectObject(dc,c->font ? c->font : GetStockObject(SYSTEM_FONT));
        if (GetTextMetricsW(dc,&tm)) height=max(tm.tmHeight,1);
        if (old) SelectObject(dc,old);
        ReleaseDC(c->hwnd,dc);
    }
    c->height=c->row=height;
    if (c->owner_draw) {
        RECT rect={0};
        GetClientRect(c->hwnd,&rect);
        MEASUREITEMSTRUCT m={.CtlType=ODT_COMBOBOX,.CtlID=c->id,.itemID=(UINT)-1,
            .itemWidth=rect.right,.itemHeight=height};
        SendMessageW(c->owner,WM_MEASUREITEM,c->id,(LPARAM)&m);
        if (c->dead) return;
        if (m.itemHeight && m.itemHeight<=0xff) c->height=m.itemHeight;
        m.itemID=0;
        m.itemHeight=height;
        SendMessageW(c->owner,WM_MEASUREITEM,c->id,(LPARAM)&m);
        if (c->dead) return;
        if (m.itemHeight && m.itemHeight<=0xff) c->row=m.itemHeight;
    }
    combo_resize(c);
}

static void combo_paint_item(struct combo_state *c, HDC dc,RECT rect,int i,BOOL field)
{
    BOOL focus=GetFocus()==c->hwnd;
    BOOL selected=field ? (focus && !c->dropped) : i==c->hover;
    BOOL disabled=!IsWindowEnabled(c->hwnd);
    int saved=SaveDC(dc);
    if (!saved) return;
    IntersectClipRect(dc,rect.left,rect.top,rect.right,rect.bottom);
    SelectObject(dc,c->font ? c->font : GetStockObject(SYSTEM_FONT));
    SetTextColor(dc,GetSysColor(disabled ? COLOR_GRAYTEXT : selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
    SetBkColor(dc,GetSysColor(selected ? COLOR_HIGHLIGHT : COLOR_WINDOW));
    SetBkMode(dc,TRANSPARENT);
    FillRect(dc,&rect,GetSysColorBrush(selected ? COLOR_HIGHLIGHT : disabled ? COLOR_BTNFACE : COLOR_WINDOW));
    if (c->owner_draw) {
        DRAWITEMSTRUCT draw={.CtlType=ODT_COMBOBOX,.CtlID=c->id,.itemID=i,
            .itemAction=ODA_DRAWENTIRE,.hwndItem=c->hwnd,.hDC=dc,.rcItem=rect,
            .itemState=(field ? ODS_COMBOBOXEDIT : 0) | (selected ? ODS_SELECTED : 0) |
                ((focus && selected) ? ODS_FOCUS : 0) | (disabled ? ODS_DISABLED : 0),
            .itemData=i>=0 ? c->entries[i].data : 0};
        SendMessageW(c->owner,WM_DRAWITEM,c->id,(LPARAM)&draw);
    } else {
        if (i>=0) {
            LPCWSTR text=c->entries[i].text;
            ExtTextOutW(dc,rect.left+2,rect.top,ETO_CLIPPED,&rect,text,lstrlenW(text),NULL);
        }
        if (selected && focus) DrawFocusRect(dc,&rect);
    }
    RestoreDC(dc,saved);
}

static void combo_paint(struct combo_state *c,HWND hwnd,HDC dc)
{
    RECT rect;
    if (!GetClientRect(hwnd,&rect)) return;
    FillRect(dc,&rect,GetSysColorBrush(COLOR_WINDOW));
    FrameRect(dc,&rect,GetSysColorBrush(COLOR_WINDOWFRAME));
    InflateRect(&rect,-1,-1);
    if (hwnd==c->hwnd) {
        RECT arrow=rect;
        arrow.left=max(rect.left,rect.right-GetSystemMetrics(SM_CXVSCROLL));
        FillRect(dc,&arrow,GetSysColorBrush(COLOR_BTNFACE));
        control_bevel(dc,arrow,c->dropped);
        int x=(arrow.left+arrow.right)/2, y=(arrow.top+arrow.bottom)/2-2;
        HBRUSH brush=GetSysColorBrush(IsWindowEnabled(hwnd) ? COLOR_BTNTEXT : COLOR_GRAYTEXT);
        for (int w=3;w>=0;w--,y++) {
            RECT line={x-w,y,x+w+1,y+1};
            if (line.left>=arrow.left && line.right<=arrow.right) FillRect(dc,&line,brush);
        }
        rect.right=arrow.left;
        InflateRect(&rect,-2,-2);
        if (!c->edit) combo_paint_item(c,dc,rect,c->current,TRUE);
    } else {
        for (int i=c->top;i<c->count && rect.top<rect.bottom;i++) {
            RECT row=rect;
            row.bottom=min(row.bottom,row.top+c->row);
            combo_paint_item(c,dc,row,i,FALSE);
            if (c->dead || !c->dropped || c->list!=hwnd) break;
            rect.top=row.bottom;
        }
    }
}

static const WCHAR combo_property[]=L"Execute.ComboBox";
static void combo_release(struct combo_state *c)
{
    if (!--c->refs) HeapFree(GetProcessHeap(),0,c);
}

static LRESULT CALLBACK combo_list_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_NCCREATE)
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,(LONG_PTR)((CREATESTRUCTW *)lp)->lpCreateParams);
    if (msg==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg==WM_ERASEBKGND) return TRUE;
    if (msg==WM_PAINT || msg==WM_PRINTCLIENT) {
        HWND owner=(HWND)GetWindowLongPtrW(hwnd,GWLP_USERDATA);
        struct combo_state *c=GetPropW(owner,combo_property);
        PAINTSTRUCT ps;
        HDC dc=wp ? (HDC)wp : BeginPaint(hwnd,&ps);
        if (dc) {
            if (c && c->list==hwnd && c->dropped) {
                c->refs++;
                combo_paint(c,hwnd,dc);
                combo_release(c);
            }
            if (!wp) EndPaint(hwnd,&ps);
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static ATOM combo_list_class(void)
{
    static CRITICAL_SECTION lock={.LockCount=-1};
    static ATOM atom;
    EnterCriticalSection(&lock);
    if (!atom) {
        WNDCLASSEXW info={.cbSize=sizeof(info),.style=CS_DBLCLKS|CS_GLOBALCLASS,
            .lpfnWndProc=combo_list_proc,.hInstance=GetModuleHandleW(L"user32.dll"),.lpszClassName=L"ComboLBox"};
        atom=register_class_ex_w(&info);
    }
    ATOM result=atom;
    LeaveCriticalSection(&lock);
    return result;
}

static BOOL combo_ensure_list(struct combo_state *c)
{
    if (c->list && IsWindow(c->list)) return TRUE;
    ATOM atom=combo_list_class();
    if (!atom) return FALSE;
    c->list=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,MAKEINTRESOURCEW(atom),L"",WS_POPUP,
        0,0,1,1,GetAncestor(c->hwnd,GA_ROOT),NULL,GetModuleHandleW(L"user32.dll"),c->hwnd);
    return c->list && !c->dead;
}

static BOOL combo_rects(HWND hwnd,RECT *field,RECT *button)
{
    RECT client;
    if (!GetClientRect(hwnd,&client)) return FALSE;
    InflateRect(&client,-1,-1);
    *button=client;
    button->left=max(client.left,client.right-GetSystemMetrics(SM_CXVSCROLL));
    client.right=button->left;
    InflateRect(&client,-2,-2);
    *field=client;
    return TRUE;
}

BOOL WINAPI GetComboBoxInfo(HWND hwnd,COMBOBOXINFO *info)
{
    struct combo_state *c=GetPropW(hwnd,combo_property);
    if (!c || !info || info->cbSize<sizeof(*info)) return FALSE;
    c->refs++;
    BOOL ok=combo_ensure_list(c) && combo_rects(hwnd,&info->rcItem,&info->rcButton);
    if (ok) {
        info->stateButton=c->dropped ? STATE_SYSTEM_PRESSED : 0;
        if (info->rcButton.right<=info->rcButton.left) info->stateButton|=STATE_SYSTEM_INVISIBLE;
        info->hwndCombo=hwnd;
        info->hwndItem=c->edit;
        info->hwndList=c->list;
    }
    combo_release(c);
    return ok;
}

static void combo_edit_layout(struct combo_state *c)
{
    RECT field,button;
    if (c->edit && combo_rects(c->hwnd,&field,&button))
        SetWindowPos(c->edit,NULL,field.left,field.top,max(1,field.right-field.left),
            max(1,field.bottom-field.top),SWP_NOZORDER|SWP_NOACTIVATE);
}

static LRESULT CALLBACK combo_edit_proc(HWND edit,UINT msg,WPARAM wp,LPARAM lp)
{
    HWND parent=GetParent(edit);
    struct combo_state *c=GetPropW(parent,combo_property);
    if (c && c->edit==edit) {
        if ((msg==WM_SYSKEYDOWN && (wp==VK_UP || wp==VK_DOWN)) ||
            (msg==WM_KEYDOWN && (wp==VK_UP || wp==VK_DOWN || wp==VK_F4 || wp==VK_NEXT ||
              wp==VK_PRIOR || (c->dropped && (wp==VK_RETURN || wp==VK_ESCAPE)))))
            return SendMessageW(parent,msg,wp,lp);
        if (msg==WM_GETDLGCODE && c->dropped && (wp==VK_ESCAPE || wp==VK_RETURN))
            return DLGC_WANTMESSAGE;
        if (msg==WM_NCDESTROY) c->edit=NULL;
    }
    return production_edit_proc(edit,msg,wp,lp);
}

static BOOL combo_create_edit(struct combo_state *c)
{
    DWORD style=WS_VISIBLE|WS_CHILD|WS_CLIPSIBLINGS;
    if (c->style&CBS_AUTOHSCROLL) style|=ES_AUTOHSCROLL;
    if (c->style&CBS_LOWERCASE) style|=ES_LOWERCASE;
    if (c->style&CBS_UPPERCASE) style|=ES_UPPERCASE;
    if (c->style&WS_DISABLED) style|=WS_DISABLED;
    HWND edit=CreateWindowExW(WS_EX_NOPARENTNOTIFY,L"Edit",L"",style,0,0,1,1,c->hwnd,(HMENU)1001,
                              GetModuleHandleW(L"user32.dll"),NULL);
    if (!edit || c->dead) return FALSE;
    c->edit=edit;
    if (!SetWindowLongPtrW(edit,GWLP_WNDPROC,(LONG_PTR)combo_edit_proc)) return FALSE;
    combo_edit_layout(c);
    return !c->dead;
}

static void combo_open(struct combo_state *c)
{
    if (c->dropped || c->closing || c->dead || !IsWindowEnabled(c->hwnd)) return;
    c->dropped=TRUE;
    c->original=c->hover=c->current;
    combo_notify(c,CBN_DROPDOWN);
    if (c->dead || !c->dropped) return;
    RECT rect;
    if (!GetWindowRect(c->hwnd,&rect)) goto fail;
    int width=max(rect.right-rect.left,c->drop_width);
    int rows=max(1,(c->drop_height-(rect.bottom-rect.top)-2)/c->row);
    c->visible=min(rows,max(1,c->count));
    int height=c->visible*c->row+2;
    int y=rect.bottom;
    if (y+height>GetSystemMetrics(SM_CYSCREEN) && rect.top>=height) y=rect.top-height;
    combo_ensure_visible(c,c->current);
    if (!combo_ensure_list(c)) goto fail;
    if (!SetWindowPos(c->list,NULL,rect.left,y,width,height,SWP_NOACTIVATE|SWP_NOZORDER)) goto fail;
    ShowWindow(c->list,SW_SHOWNOACTIVATE);
    SetCapture(c->hwnd);
    combo_redraw(c);
    return;
fail:
    c->dropped=FALSE;
    combo_notify(c,CBN_CLOSEUP);
}

static void combo_close(struct combo_state *c,BOOL commit)
{
    if (!c->dropped || c->closing || c->dead) return;
    c->closing=TRUE;
    if (!commit) {
        if (c->current!=c->original) combo_select(c,c->original,FALSE);
    }
    else if (c->hover>=0) combo_select(c,c->hover,TRUE);
    combo_notify(c,commit ? CBN_SELENDOK : CBN_SELENDCANCEL);
    c->dropped=FALSE;
    if (c->list) ShowWindow(c->list,SW_HIDE);
    if (GetCapture()==c->hwnd) ReleaseCapture();
    combo_redraw(c);
    c->closing=FALSE;
    combo_notify(c,CBN_CLOSEUP);
}

static int combo_hit(struct combo_state *c,LPARAM lp)
{
    POINT pt={(short)LOWORD(lp),(short)HIWORD(lp)};
    RECT rect;
    if (!c->list || !ClientToScreen(c->hwnd,&pt) || !GetWindowRect(c->list,&rect) ||
        !PtInRect(&rect,pt) || pt.y==rect.top) return -1;
    int index=c->top+(pt.y-rect.top-1)/c->row;
    return index<c->count ? index : -1;
}

static LRESULT combo_dispatch(struct combo_state *c,UINT msg,WPARAM wp,LPARAM lp)
{
    HWND hwnd=c->hwnd;
    int index=(int)wp;
    switch (msg) {
    case WM_CREATE:
        combo_measure(c);
        if (!c->dead && (c->style&3)==CBS_DROPDOWN && !combo_create_edit(c)) return -1;
        return c->dead ? -1 : 0;
    case WM_NCDESTROY:
        RemovePropW(hwnd,combo_property);
        c->dead=TRUE;
        if (c->list && IsWindow(c->list)) DestroyWindow(c->list);
        combo_reset(c);
        combo_release(c);
        break;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS|DLGC_WANTCHARS|
            (c->dropped && (wp==VK_ESCAPE || wp==VK_RETURN) ? DLGC_WANTMESSAGE : 0);
    case WM_SIZE: combo_edit_layout(c); break;
    case WM_COMMAND:
        if (c->edit && (HWND)lp==c->edit && !c->updating) {
            switch (HIWORD(wp)) {
            case EN_UPDATE: combo_notify(c,CBN_EDITUPDATE); break;
            case EN_CHANGE:
                c->current=c->hover=-1;
                combo_notify(c,CBN_EDITCHANGE);
                break;
            case EN_SETFOCUS: combo_notify(c,CBN_SETFOCUS); break;
            case EN_KILLFOCUS: combo_close(c,FALSE); combo_notify(c,CBN_KILLFOCUS); break;
            case EN_ERRSPACE: combo_notify(c,CBN_ERRSPACE); break;
            }
        }
        return 0;
    case WM_GETFONT: return (LRESULT)c->font;
    case WM_SETFONT:
        c->font=(HFONT)wp;
        if (c->edit) SendMessageW(c->edit,msg,wp,lp);
        if (!c->owner_draw) combo_measure(c);
        if (LOWORD(lp)) combo_redraw(c);
        return 0;
    case WM_GETTEXT: case WM_GETTEXTLENGTH: {
        if (c->edit) return SendMessageW(c->edit,msg,wp,lp);
        LPCWSTR text=c->current>=0 && c->strings ? c->entries[c->current].text : L"";
        int length=lstrlenW(text);
        if (msg==WM_GETTEXTLENGTH) return length;
        if (!wp || !lp) return 0;
        length=min((WPARAM)length,wp-1);
        for (int i=0;i<length;i++) ((WCHAR *)lp)[i]=text[i];
        ((WCHAR *)lp)[length]=0;
        return length;
    }
    case WM_SETTEXT:
        if (!c->edit) return CB_ERR;
        ++c->updating;
        LRESULT written=SendMessageW(c->edit,msg,wp,lp);
        --c->updating;
        return written;
    case CB_GETCOMBOBOXINFO: return GetComboBoxInfo(hwnd,(COMBOBOXINFO *)lp);
    case CB_GETEDITSEL: return c->edit ? SendMessageW(c->edit,EM_GETSEL,wp,lp) : CB_ERR;
    case CB_SETEDITSEL:
        return c->edit ? SendMessageW(c->edit,EM_SETSEL,(int)(short)LOWORD(lp),(int)(short)HIWORD(lp)) : CB_ERR;
    case CB_LIMITTEXT: return c->edit ? SendMessageW(c->edit,EM_LIMITTEXT,wp,lp) : TRUE;
    case WM_CUT: case WM_COPY: case WM_PASTE: case WM_CLEAR: case WM_UNDO:
        if (c->edit) return SendMessageW(c->edit,msg,wp,lp);
        break;
    case WM_WINDOWPOSCHANGING: {
        WINDOWPOS *pos=(void *)lp;
        if (pos && !(pos->flags&SWP_NOSIZE) && pos->cy!=c->height+6) {
            if (pos->cy>c->height+6) c->drop_height=pos->cy;
            pos->cy=c->height+6;
        }
        break;
    }
    case CB_INITSTORAGE:
        if (index<0 || index>INT_MAX-c->count || !combo_reserve(c,c->count+index)) return CB_ERRSPACE;
        return c->capacity;
    case CB_ADDSTRING: return combo_insert(c,-1,lp,TRUE);
    case CB_INSERTSTRING: return combo_insert(c,index,lp,FALSE);
    case CB_DELETESTRING: return combo_remove(c,index);
    case CB_RESETCONTENT:
        combo_reset(c);
        combo_edit_text(c,L"");
        combo_redraw(c);
        return 0;
    case CB_GETCOUNT: return c->count;
    case CB_GETCURSEL: return c->current;
    case CB_SETCURSEL: return combo_select(c,index,FALSE);
    case CB_FINDSTRING: case CB_FINDSTRINGEXACT: case CB_SELECTSTRING: {
        int found=combo_find(c,index,lp,msg==CB_FINDSTRINGEXACT);
        if (msg==CB_SELECTSTRING && found>=0) combo_select(c,found,FALSE);
        return found;
    }
    case CB_GETLBTEXT: case CB_GETLBTEXTLEN: {
        if (wp>=(UINT)c->count || (msg==CB_GETLBTEXT && !lp)) return CB_ERR;
        if (!c->strings) {
            if (msg==CB_GETLBTEXT) *(ULONG_PTR *)lp=c->entries[index].data;
            return sizeof(ULONG_PTR);
        }
        LPCWSTR text=c->entries[index].text;
        int len=lstrlenW(text);
        if (msg==CB_GETLBTEXT)
            for (int i=0;i<=len;i++) ((WCHAR *)lp)[i]=text[i];
        return len;
    }
    case CB_GETITEMDATA:
        return wp<(UINT)c->count ? (LRESULT)c->entries[index].data : CB_ERR;
    case CB_SETITEMDATA:
        if (wp>=(UINT)c->count) return CB_ERR;
        c->entries[index].data=lp;
        c->serial++;
        if (c->current==index || c->dropped) combo_redraw(c);
        return 0;
    case CB_GETITEMHEIGHT: return index==-1 ? c->height : c->row;
    case CB_SETITEMHEIGHT:
        if (lp<=0 || lp>0xff) return CB_ERR;
        if (index==-1) {
            c->height=lp;
            combo_resize(c);
        } else c->row=lp;
        combo_redraw(c);
        return 0;
    case CB_GETTOPINDEX: return c->top;
    case CB_SETTOPINDEX:
        c->top=max(0,min(index,c->count-1));
        combo_redraw(c);
        return 0;
    case CB_GETDROPPEDSTATE: return c->dropped;
    case CB_SHOWDROPDOWN:
        if (wp) combo_open(c);
        else combo_close(c,FALSE);
        return TRUE;
    case CB_SETDROPPEDWIDTH: case CB_GETDROPPEDWIDTH: case CB_GETDROPPEDCONTROLRECT: {
        RECT r;
        if (!GetWindowRect(hwnd,&r)) return CB_ERR;
        if (msg==CB_SETDROPPEDWIDTH) {
            if (index<0 || index>0x7fff) return CB_ERR;
            c->drop_width=index;
        }
        int width=max(c->drop_width,r.right-r.left);
        if (msg!=CB_GETDROPPEDCONTROLRECT) return width;
        if (!lp) return CB_ERR;
        r.right=r.left+width;
        r.bottom=r.top+c->drop_height;
        *(RECT *)lp=r;
        return TRUE;
    }
    case WM_SETFOCUS:
        if (c->edit) {
            SetFocus(c->edit);
            if (!c->dead && c->edit) SendMessageW(c->edit,EM_SETSEL,0,-1);
            return 0;
        }
        combo_redraw(c);
        combo_notify(c,CBN_SETFOCUS);
        return 0;
    case WM_KILLFOCUS:
        if (c->edit && (HWND)wp==c->edit) return 0;
        combo_close(c,FALSE);
        combo_redraw(c);
        combo_notify(c,CBN_KILLFOCUS);
        return 0;
    case WM_CAPTURECHANGED:
        if (c->dropped && (HWND)lp!=hwnd && (lp || !c->selecting)) combo_close(c,FALSE);
        return 0;
    case WM_ENABLE:
        if (c->edit) EnableWindow(c->edit,wp);
        if (!wp) combo_close(c,FALSE);
        combo_redraw(c);
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd);
        if (!c->dropped) combo_open(c);
        else if (combo_hit(c,lp)<0) combo_close(c,FALSE);
        return 0;
    case WM_MOUSEMOVE: case WM_LBUTTONUP:
        if (c->dropped) {
            int i=combo_hit(c,lp);
            if (i>=0) {
                if (c->hover!=i) { c->hover=i; combo_redraw(c); }
                if (msg==WM_LBUTTONUP) combo_close(c,TRUE);
            }
        }
        return 0;
    case WM_SYSKEYDOWN:
        if (wp!=VK_UP && wp!=VK_DOWN) break;
        if (c->dropped) combo_close(c,TRUE);
        else combo_open(c);
        return 0;
    case WM_MOUSEWHEEL: case WM_KEYDOWN: {
        int next=c->current;
        if (msg==WM_MOUSEWHEEL) {
            if (LOWORD(wp)&(MK_CONTROL|MK_SHIFT)) break;
            next+=((short)HIWORD(wp)>0 ? -1 : 1);
        } else switch (wp) {
        case VK_F4:
            if (c->dropped) combo_close(c,TRUE);
            else combo_open(c);
            return 0;
        case VK_ESCAPE: case VK_RETURN: combo_close(c,wp==VK_RETURN); return 0;
        case VK_HOME: next=0; break;
        case VK_END: next=c->count-1; break;
        case VK_DOWN: case VK_RIGHT: next++; break;
        case VK_UP: case VK_LEFT: next--; break;
        case VK_NEXT: next+=max(1,c->visible); break;
        case VK_PRIOR: next-=max(1,c->visible); break;
        default: return DefWindowProcW(hwnd,msg,wp,lp);
        }
        if (c->count) combo_select(c,max(0,min(next,c->count-1)),TRUE);
        return 0;
    }
    case WM_CHAR:
        if (c->edit) return SendMessageW(c->edit,msg,wp,lp);
        if (c->strings && wp>=32 && wp<0x10000) {
            WCHAR prefix[2]={(WCHAR)wp,0};
            int i=combo_find(c,c->current,(LPARAM)prefix,FALSE);
            if (i>=0) combo_select(c,i,TRUE);
        }
        return 0;
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT: case WM_PRINTCLIENT: {
        PAINTSTRUCT ps;
        HDC dc=wp ? (HDC)wp : BeginPaint(hwnd,&ps);
        if (dc) {
            combo_paint(c,hwnd,dc);
            if (!wp) EndPaint(hwnd,&ps);
        }
        return 0;
    }
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static LRESULT CALLBACK combo_control_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_NCCREATE) {
        CREATESTRUCTW *cs=(void *)lp;
        if ((cs->style&3)<CBS_DROPDOWN || (cs->style&CBS_OWNERDRAWVARIABLE)) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return FALSE;
        }
        return TRUE;
    }
    struct combo_state *c=GetPropW(hwnd,combo_property);
    if (!c && msg==WM_CREATE) {
        CREATESTRUCTW *cs=(void *)lp;
        c=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*c));
        if (!c) return -1;
        c->hwnd=hwnd;
        c->owner=cs->hwndParent;
        c->id=GetDlgCtrlID(hwnd);
        c->style=cs->style;
        c->refs=1;
        c->current=c->hover=c->original=-1;
        c->owner_draw=!!(cs->style&CBS_OWNERDRAWFIXED);
        c->strings=!c->owner_draw || (cs->style&CBS_HASSTRINGS);
        c->drop_height=max(1,cs->cy);
        if (!SetPropW(hwnd,combo_property,c)) {
            combo_release(c);
            return -1;
        }
    }
    if (!c) return DefWindowProcW(hwnd,msg,wp,lp);
    /* Owner notifications may synchronously destroy this control. */
    c->refs++;
    LRESULT result=combo_dispatch(c,msg,wp,lp);
    combo_release(c);
    return result;
}
