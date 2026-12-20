/* Report and owner-data list views. Item data and callback buffers live in
 * the guest, including when the application subclasses the control. */
#include "classic-view.h"

struct list_cell { WCHAR *label; INT image; };
struct list_item {
    LPARAM data;
    UINT state;
    int n;
    struct list_cell *cells;
};
struct column {
    WCHAR *label;
    int width,fmt,subitem,order,image;
    LPARAM data;
};
struct list {
    HWND hwnd,header,edit;
    INT edit_index;
    LPARAM edit_data;
    BOOL edit_busy,edit_changed;
    struct control_font face;
    ArrayPtr items,columns;
    INT count,ncols,top,height,mark,focus,hot,refs;
    UINT *states;
    HIMAGELIST images[3];
    COLORREF bg,text,text_bg;
    DWORD style,ex;
    BOOL unicode,redraw,destroyed;
};

static struct list *get_list(HWND w) { return (void *)GetWindowLongPtrW(w,0); }
static void release_list(struct list *s);
static struct list_item *row(struct list *s,INT i) { return execute_DPA_GetPtr(s->items,i); }
static struct column *column(struct list *s,INT i) { return execute_DPA_GetPtr(s->columns,i); }
static int head_height(struct list *s)
{
    return (s->style&LVS_TYPEMASK)==LVS_REPORT && !(s->style&LVS_NOCOLUMNHEADER) ? s->height+4 : 0;
}
static int visible_rows(struct list *s)
{
    RECT r;
    if (!GetClientRect(s->hwnd,&r)) return 1;
    int count=(r.bottom-head_height(s))/s->height;
    return max(count,1);
}
static void invalidate_list(struct list *s)
{
    if (!s->destroyed && s->redraw) InvalidateRect(s->hwnd,NULL,FALSE);
}
static void update_header(struct list *s)
{
    RECT r;
    if (s->header && GetClientRect(s->hwnd,&r)) {
        SetWindowPos(s->header,NULL,0,0,r.right,head_height(s),SWP_NOZORDER|SWP_NOACTIVATE);
        InvalidateRect(s->header,NULL,FALSE);
    }
    invalidate_list(s);
}
static void free_row(struct list_item *r)
{
    if (!r) return;
    for (int i=0;i<r->n;++i) view_free(r->cells[i].label);
    view_free(r->cells);
    view_free(r);
}
static void free_column(struct column *c)
{
    if (c) { view_free(c->label); view_free(c); }
}
static void clear_rows(struct list *s)
{
    if (!(s->style&LVS_OWNERDATA))
        for (int i=s->count-1;i>=0;--i) free_row(execute_DPA_DeletePtr(s->items,i));
    view_free(s->states);
    s->states=NULL;
    s->count=s->top=0;
    s->focus=s->mark=s->hot=-1;
}

static UINT state_at(struct list *s,int index)
{
    if (index<0 || index>=s->count) return 0;
    return s->style&LVS_OWNERDATA ? s->states[index] : row(s,index)->state;
}
static LPARAM data_at(struct list *s,int index)
{
    struct list_item *r=row(s,index);
    return r ? r->data : 0;
}

/* Wine sends a click notification before the activation notification.
 * The owner can remove the row or even destroy the control in between. */
static void activate_row(struct list *s,int index,int sub,POINT pt)
{
    if (s->destroyed || index<0 || index>=s->count) return;
    NMITEMACTIVATE item={.iItem=index,.iSubItem=sub,.ptAction=pt,.lParam=data_at(s,index),
                         .uOldState=state_at(s,index),.uChanged=LVIF_STATE};
    item.uNewState=item.uOldState|LVIS_ACTIVATING;
    if (GetKeyState(VK_CONTROL)<0) item.uKeyFlags|=LVKF_CONTROL;
    if (GetKeyState(VK_SHIFT)<0) item.uKeyFlags|=LVKF_SHIFT;
    if (GetKeyState(VK_MENU)<0) item.uKeyFlags|=LVKF_ALT;
    notify_owner(s->hwnd,&item.hdr,LVN_ITEMACTIVATE);
}

static BOOL set_state(struct list *s,int i,UINT value,UINT mask)
{
    if (i==-1) {
        for (int j=0;j<s->count && !s->destroyed;++j)
            if (((state_at(s,j)^value)&mask) && !set_state(s,j,value,mask)) return FALSE;
        return TRUE;
    }
    if (i<0 || i>=s->count) return FALSE;
    UINT old=state_at(s,i),next=(old&~mask)|(value&mask);
    if (old==next) return TRUE;
    NMLISTVIEW n={.iItem=i,.uOldState=old,.uNewState=next,.uChanged=LVIF_STATE,.lParam=data_at(s,i)};
    if (!(s->style&LVS_OWNERDATA) && notify_owner(s->hwnd,&n.hdr,LVN_ITEMCHANGING)) return FALSE;
    if (s->destroyed || i>=s->count) return FALSE;
    if ((next&LVIS_FOCUSED) && s->focus!=i && s->focus>=0)
        set_state(s,s->focus,0,LVIS_FOCUSED);
    if ((s->style&LVS_SINGLESEL) && (next&LVIS_SELECTED) && !(old&LVIS_SELECTED))
        for (int j=0;j<s->count && !s->destroyed;++j)
            if (j!=i && (state_at(s,j)&LVIS_SELECTED)) set_state(s,j,0,LVIS_SELECTED);
    if (s->destroyed || i>=s->count) return FALSE;
    if (next&LVIS_FOCUSED) s->focus=i;
    else if (s->focus==i) s->focus=-1;
    if (s->style&LVS_OWNERDATA) s->states[i]=next;
    else row(s,i)->state=next;
    invalidate_list(s);
    notify_owner(s->hwnd,&n.hdr,LVN_ITEMCHANGED);
    return TRUE;
}

static BOOL set_cell(struct list_item *r,LVITEMW *item,BOOL wide)
{
    int sub=item->iSubItem;
    if (!r || sub<0 || sub==INT_MAX) return FALSE;
    if (item->mask&(LVIF_TEXT|LVIF_IMAGE)) {
        if (sub>=r->n) {
            struct list_cell *p=view_alloc(((SIZE_T)sub+1)*sizeof(*p));
            if (!p) return FALSE;
            for (int j=0;j<r->n;++j) p[j]=r->cells[j];
            for (int j=r->n;j<=sub;++j) p[j].image=I_IMAGENONE;
            view_free(r->cells);
            r->cells=p;
            r->n=sub+1;
        }
        if ((item->mask&LVIF_TEXT) && !set_label(&r->cells[sub].label,item->pszText,wide)) return FALSE;
        if (item->mask&LVIF_IMAGE) r->cells[sub].image=item->iImage;
    }
    if (item->mask&LVIF_PARAM) r->data=item->lParam;
    return TRUE;
}

static BOOL read_cell(struct list *s,LVITEMW *item,BOOL wide)
{
    int i=item->iItem,sub=item->iSubItem;
    if (i<0 || i>=s->count || sub<0) return FALSE;
    struct list_item *r=row(s,i);
    struct list_cell *cell=r && sub<r->n ? &r->cells[sub] : NULL;
    WCHAR *label=cell ? cell->label : NULL;
    int image=cell ? cell->image : I_IMAGENONE;
    if (item->mask&LVIF_PARAM) item->lParam=r ? r->data : 0;
    if (item->mask&LVIF_STATE) item->state=state_at(s,i)&item->stateMask;
    UINT ask=0;
    if ((item->mask&LVIF_TEXT) && (!r || label==LPSTR_TEXTCALLBACKW)) ask|=LVIF_TEXT;
    if ((item->mask&LVIF_IMAGE) && (!r || image==I_IMAGECALLBACK)) ask|=LVIF_IMAGE;
    if (!r && (item->mask&LVIF_PARAM)) ask|=LVIF_PARAM;
    if ((item->mask&LVIF_TEXT) && !(ask&LVIF_TEXT)) get_label(label,item->pszText,item->cchTextMax,wide);
    if ((item->mask&LVIF_IMAGE) && !(ask&LVIF_IMAGE)) item->iImage=image;
    if (!ask) return TRUE;
    NMLVDISPINFOW n={.item={.mask=ask,.iItem=i,.iSubItem=sub,.iImage=I_IMAGENONE,.lParam=r ? r->data : 0}};
    WCHAR *tmp=NULL;
    if ((ask&LVIF_TEXT) && item->cchTextMax>0) {
        n.item.cchTextMax=item->cchTextMax;
        if (wide) n.item.pszText=item->pszText;
        else n.item.pszText=tmp=view_alloc((SIZE_T)item->cchTextMax*sizeof(WCHAR));
        if (!n.item.pszText) return FALSE;
        n.item.pszText[0]=0;
    }
    notify_owner(s->hwnd,&n.hdr,LVN_GETDISPINFOW);
    if (ask&LVIF_IMAGE) item->iImage=n.item.iImage;
    if (ask&LVIF_PARAM) item->lParam=n.item.lParam;
    if ((ask&LVIF_TEXT) && n.item.pszText!=item->pszText)
        get_label(n.item.pszText,item->pszText,item->cchTextMax,wide);
    if ((n.item.mask&LVIF_DI_SETITEM) && r && !s->destroyed && row(s,i)==r)
        set_cell(r,&n.item,TRUE);
    view_free(tmp);
    return !s->destroyed;
}

static int insert_row(struct list *s,LVITEMW *item,BOOL wide)
{
    if (!item || item->iItem<0 || item->iSubItem || s->count==INT_MAX || (s->style&LVS_OWNERDATA)) return -1;
    int index=min(s->count,item->iItem);
    struct list_item *r=view_alloc(sizeof(*r));
    if (!r || !set_cell(r,item,wide) || execute_DPA_InsertPtr(s->items,index,r)<0) {
        free_row(r);
        return -1;
    }
    ++s->count;
    if (s->edit && s->edit_index>=index) ++s->edit_index;
    if (s->focus>=index) ++s->focus;
    if (s->mark>=index) ++s->mark;
    if (item->mask&LVIF_STATE) set_state(s,index,item->state,item->stateMask);
    if (!s->destroyed && row(s,index)==r) {
        NMLISTVIEW n={.iItem=index,.lParam=r->data};
        notify_owner(s->hwnd,&n.hdr,LVN_INSERTITEM);
    }
    invalidate_list(s);
    return index;
}

static int insert_column(struct list *s,int i,LVCOLUMNW *input,BOOL wide,BOOL insert)
{
    if (i<0 || !input || (insert && s->ncols==INT_MAX)) return -1;
    struct column *c;
    if (insert) {
        i=min(i,s->ncols);
        if (!(c=view_alloc(sizeof(*c)))) return -1;
        c->subitem=c->order=i;
        c->width=80;
        c->image=I_IMAGENONE;
    } else if (!(c=column(s,i))) return -1;
    if ((input->mask&LVCF_TEXT) && !set_label(&c->label,input->pszText,wide)) {
        if (insert) free_column(c);
        return -1;
    }
    if (input->mask&LVCF_FMT) c->fmt=input->fmt;
    if (input->mask&LVCF_WIDTH) c->width=max(input->cx,0);
    if (input->mask&LVCF_IMAGE) c->image=input->iImage;
    if (input->mask&LVCF_SUBITEM) c->subitem=input->iSubItem;
    if (input->mask&LVCF_ORDER) c->order=input->iOrder;
    if (insert) {
        if (execute_DPA_InsertPtr(s->columns,i,c)<0) { free_column(c); return -1; }
        ++s->ncols;
    }
    update_header(s);
    return i;
}

static BOOL get_column(struct list *s,int i,LVCOLUMNW *out,BOOL wide)
{
    struct column *c=column(s,i);
    if (!c || !out) return FALSE;
    if (out->mask&LVCF_TEXT) get_label(c->label,out->pszText,out->cchTextMax,wide);
    if (out->mask&LVCF_WIDTH) out->cx=c->width;
    if (out->mask&LVCF_FMT) out->fmt=c->fmt;
    if (out->mask&LVCF_IMAGE) out->iImage=c->image;
    if (out->mask&LVCF_SUBITEM) out->iSubItem=c->subitem;
    if (out->mask&LVCF_ORDER) out->iOrder=c->order;
    return TRUE;
}

static int column_at(struct list *s,int x)
{
    if (!s->ncols) return 0;
    for (int j=0;j<s->ncols;++j)
        if ((x-=column(s,j)->width)<0) return j;
    return -1;
}
static BOOL item_rect(struct list *s,int i,int sub,RECT *r)
{
    if (!r || i<0 || i>=s->count || !GetClientRect(s->hwnd,r)) return FALSE;
    r->top=head_height(s)+(i-s->top)*s->height;
    r->bottom=r->top+s->height;
    if (sub>=0 && s->ncols) {
        if (sub>=s->ncols) return FALSE;
        for (int j=0;j<sub;++j) r->left+=column(s,j)->width;
        r->right=r->left+column(s,sub)->width;
    }
    return TRUE;
}
static int hit_item(struct list *s,LVHITTESTINFO *hit,BOOL sub)
{
    int y=hit->pt.y-head_height(s);
    RECT r;
    int i=y>=0 ? s->top+y/s->height : -1;
    int col=column_at(s,hit->pt.x);
    if (sub) hit->iSubItem=max(col,0);
    hit->flags=LVHT_NOWHERE;
    if (i<0 || i>=s->count || col<0 || !GetClientRect(s->hwnd,&r) || !PtInRect(&r,hit->pt)) i=-1;
    else hit->flags=LVHT_ONITEMLABEL;
    return hit->iItem=i;
}
static BOOL ensure_row(struct list *s,int i)
{
    if (i<0 || i>=s->count) return FALSE;
    int page=visible_rows(s);
    if (i<s->top) s->top=i;
    else if (i-s->top>=page) s->top=i-page+1;
    invalidate_list(s);
    return TRUE;
}
static void select_row(struct list *s,int i)
{
    BOOL ctrl=GetKeyState(VK_CONTROL)<0;
    if (!ctrl && !(s->style&LVS_SINGLESEL)) set_state(s,-1,0,LVIS_SELECTED);
    if (i<0 || s->destroyed) return;
    UINT state=LVIS_FOCUSED;
    if (!ctrl || !(state_at(s,i)&LVIS_SELECTED)) state|=LVIS_SELECTED;
    if (set_state(s,i,state,LVIS_SELECTED|LVIS_FOCUSED) && !s->destroyed) {
        s->mark=i;
        ensure_row(s,i);
    }
}

/* The owner can query and subclass the edit in both notifications. It can
 * also repopulate the list or destroy either window before returning. */
static BOOL end_label_edit(struct list *s,BOOL save,BOOL restore_focus)
{
    HWND edit=s->edit;
    if (!edit || s->edit_busy) return FALSE;
    s->edit_busy=TRUE;
    int i=s->edit_index;
    if (i>=0 && i<s->count) {
        struct list_item *r=row(s,i);
        NMLVDISPINFOW n={.item={.iItem=i,.lParam=s->edit_data}};
        WCHAR text[MAX_PATH];
        text[0]=0;
        char ansi[MAX_PATH];
        BOOL wide=s->unicode;
        if (save && s->edit_changed) {
            SendMessageW(edit,WM_GETTEXT,MAX_PATH,(LPARAM)text);
            if (!wide) get_label(text,(WCHAR *)ansi,MAX_PATH,FALSE);
            n.item.mask=LVIF_TEXT;
            n.item.pszText=wide ? text : (WCHAR *)ansi;
            n.item.cchTextMax=MAX_PATH;
        }
        if (!s->destroyed && s->edit==edit &&
            notify_owner(s->hwnd,&n.hdr,wide ? LVN_ENDLABELEDITW : LVN_ENDLABELEDITA) &&
            !s->destroyed && s->edit==edit && s->edit_index==i && r && row(s,i)==r &&
            n.item.pszText && (!r->n || r->cells[0].label!=LPSTR_TEXTCALLBACKW))
            set_cell(r,&(LVITEMW){.mask=LVIF_TEXT,.pszText=n.item.pszText},wide);
    }
    if (s->edit==edit) {
        s->edit=NULL;
        if (restore_focus && !s->destroyed && GetFocus()==edit) SetFocus(s->hwnd);
        if (IsWindow(edit)) DestroyWindow(edit);
    }
    s->edit_busy=FALSE;
    invalidate_list(s);
    return TRUE;
}

static LRESULT CALLBACK label_proc(HWND edit,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data)
{
    struct list *s=get_list((HWND)data);
    if (s && s->edit==edit) {
        if (msg==WM_GETDLGCODE) return DefSubclassProc(edit,msg,wp,lp)|DLGC_WANTALLKEYS;
        if (msg==WM_KEYDOWN && (wp==VK_RETURN || wp==VK_ESCAPE)) {
            ++s->refs;
            end_label_edit(s,wp==VK_RETURN,TRUE);
            release_list(s);
            return 0;
        }
        if (msg==WM_NCDESTROY) s->edit=NULL;
    }
    return DefSubclassProc(edit,msg,wp,lp);
}

static HWND begin_label_edit(struct list *s,int i)
{
    if (!(s->style&LVS_EDITLABELS) || s->edit_busy) return NULL;
    if (s->edit) end_label_edit(s,TRUE,TRUE);
    if (s->destroyed || i<0 || i>=s->count) return NULL;
    s->edit_busy=TRUE;
    select_row(s,i);
    RECT r;
    WCHAR text[MAX_PATH];
    LVITEMW item={.mask=LVIF_TEXT|LVIF_PARAM,.iItem=i,.pszText=text,.cchTextMax=MAX_PATH};
    if (s->destroyed || !read_cell(s,&item,TRUE) || !item_rect(s,i,0,&r)) goto done;
    HWND edit=CreateWindowExW(0,L"Edit",text,WS_CHILD|WS_BORDER|ES_AUTOHSCROLL,
        r.left+1,r.top,max(1,r.right-r.left-2),r.bottom-r.top,s->hwnd,NULL,GetModuleHandleW(L"comctl32.dll"),NULL);
    if (!edit) goto done;
    if (s->destroyed || !SetWindowSubclass(edit,label_proc,1,(DWORD_PTR)s->hwnd)) {
        DestroyWindow(edit);
        goto done;
    }
    s->edit=edit;
    s->edit_index=i;
    s->edit_data=item.lParam;
    s->edit_changed=FALSE;
    /* Windows common controls v6 expose a MAX_PATH buffer including the
     * terminator and set EM_GETLIMITTEXT to MAX_PATH-1. */
    SendMessageW(edit,EM_LIMITTEXT,MAX_PATH-1,0);
    SendMessageW(edit,WM_SETFONT,(WPARAM)s->face.font,FALSE);
    NMLVDISPINFOW n={.item={.mask=LVIF_PARAM,.iItem=i,.lParam=item.lParam}};
    if (notify_owner(s->hwnd,&n.hdr,s->unicode ? LVN_BEGINLABELEDITW : LVN_BEGINLABELEDITA) ||
        s->destroyed || s->edit_index<0 || s->edit!=edit) {
        if (s->edit==edit) { s->edit=NULL; DestroyWindow(edit); }
        goto done;
    }
    ShowWindow(edit,SW_SHOWNOACTIVATE);
    SendMessageW(edit,EM_SETSEL,0,-1);
    SetFocus(edit);
done:
    s->edit_busy=FALSE;
    invalidate_list(s);
    return s->edit;
}

static void draw_list(struct list *s,HDC dc)
{
    RECT client;
    if (!dc || !s->redraw || !GetClientRect(s->hwnd,&client)) return;
    client.top=head_height(s);
    view_fill(dc,&client,s->bg,COLOR_WINDOW);
    HGDIOBJ font=select_control_font(dc,&s->face);
    int mode=SetBkMode(dc,TRANSPARENT);
    COLORREF old=SetTextColor(dc,GetSysColor(COLOR_WINDOWTEXT));
    int end=min(s->count,s->top+visible_rows(s)+1);
    if (s->style&LVS_OWNERDATA && end>s->top) {
        NMLVCACHEHINT hint={.iFrom=s->top,.iTo=end-1};
        notify_owner(s->hwnd,&hint.hdr,LVN_ODCACHEHINT);
    }
    for (int i=s->top;i<end && i<s->count && !s->destroyed;++i) {
        RECT bounds;
        if (!item_rect(s,i,-1,&bounds)) break;
        UINT state=state_at(s,i);
        BOOL selected=(state&LVIS_SELECTED)!=0;
        if (s->style&LVS_OWNERDRAWFIXED) {
            UINT id=GetDlgCtrlID(s->hwnd);
            DRAWITEMSTRUCT draw={.CtlType=ODT_LISTVIEW,.CtlID=id,.itemID=i,.itemAction=ODA_DRAWENTIRE,
                .itemState=(selected?ODS_SELECTED:0)|((state&LVIS_FOCUSED)?ODS_FOCUS:0),
                .hwndItem=s->hwnd,.hDC=dc,.rcItem=bounds,.itemData=data_at(s,i)};
            SendMessageW(GetParent(s->hwnd),WM_DRAWITEM,id,(LPARAM)&draw);
            continue;
        }
        if (selected) FillRect(dc,&bounds,GetSysColorBrush(COLOR_HIGHLIGHT));
        SetTextColor(dc,selected ? GetSysColor(COLOR_HIGHLIGHTTEXT) :
                         (s->text==CLR_DEFAULT ? GetSysColor(COLOR_WINDOWTEXT) : s->text));
        for (int j=0;j<max(s->ncols,1) && !s->destroyed;++j) {
            RECT r;
            if (!item_rect(s,i,j,&r) || r.left>=client.right) break;
            struct column *col=column(s,j);
            int fmt=col ? col->fmt : 0;
            WCHAR label[MAX_PATH];
            LVITEMW item={.mask=LVIF_TEXT|(j ? 0 : LVIF_IMAGE),.iItem=i,.iSubItem=j,
                          .pszText=label,.cchTextMax=MAX_PATH,.iImage=I_IMAGENONE};
            if (!read_cell(s,&item,TRUE)) break;
            if (s->ex&LVS_EX_GRIDLINES) {
                RECT border={r.left,r.bottom-1,r.right,r.bottom};
                FillRect(dc,&border,GetSysColorBrush(COLOR_3DFACE));
                border=(RECT){r.right-1,r.top,r.right,r.bottom};
                FillRect(dc,&border,GetSysColorBrush(COLOR_3DFACE));
            }
            r.left+=4;
            r.right-=4;
            if (!j) r.left+=view_icon(dc,s->images[LVSIL_SMALL],item.iImage,&r);
            if (!j && s->edit && s->edit_index==i) continue;
            if (r.right>r.left && label[0]) DrawTextW(dc,label,-1,&r,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|
                DT_END_ELLIPSIS|((fmt&LVCFMT_RIGHT)?DT_RIGHT:(fmt&LVCFMT_CENTER)?DT_CENTER:DT_LEFT));
        }
    }
    SetTextColor(dc,old);
    SetBkMode(dc,mode);
    if (font && font!=HGDI_ERROR) SelectObject(dc,font);
}

static LRESULT CALLBACK header_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    struct list *s=(void *)GetWindowLongPtrW(hwnd,0);
    if (msg==WM_CREATE) {
        s=((CREATESTRUCTW *)lp)->lpCreateParams;
        if (s && s==get_list(GetParent(hwnd))) SetWindowLongPtrW(hwnd,0,(LONG_PTR)s);
        return 0;
    }
    if (!s) return DefWindowProcW(hwnd,msg,wp,lp);
    switch (msg) {
    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd,0,0);
        s->header=NULL;
        return 0;
    case HDM_GETITEMCOUNT: return s->ncols;
    case HDM_GETITEMRECT: {
        RECT *r=(void *)lp;
        if (!r || wp>=s->ncols || !GetClientRect(hwnd,r)) return FALSE;
        for (int i=0;i<wp;++i) r->left+=column(s,i)->width;
        r->right=r->left+column(s,wp)->width;
        return TRUE;
    }
    case HDM_SETITEMW:
    case HDM_GETITEMW: {
        struct column *c=column(s,wp);
        HDITEMW *item=(void *)lp;
        if (!c || !item) return FALSE;
        if (msg==HDM_SETITEMW) {
            if ((item->mask&HDI_TEXT) && !set_label(&c->label,item->pszText,TRUE)) return FALSE;
            if (item->mask&HDI_WIDTH) c->width=max(0,item->cxy);
            if (item->mask&HDI_FORMAT) c->fmt=item->fmt;
            if (item->mask&HDI_LPARAM) c->data=item->lParam;
            if (item->mask&HDI_ORDER) c->order=item->iOrder;
            InvalidateRect(hwnd,NULL,FALSE);
            invalidate_list(s);
        } else {
            if (item->mask&HDI_TEXT) get_label(c->label,item->pszText,item->cchTextMax,TRUE);
            if (item->mask&HDI_WIDTH) item->cxy=c->width;
            if (item->mask&HDI_FORMAT) item->fmt=c->fmt|HDF_STRING;
            if (item->mask&HDI_LPARAM) item->lParam=c->data;
            if (item->mask&HDI_ORDER) item->iOrder=c->order;
        }
        return TRUE;
    }
    case HDM_ORDERTOINDEX:
        for (int i=0;i<s->ncols;++i) if (column(s,i)->order==wp) return i;
        return -1;
    case WM_LBUTTONUP: {
        int i=column_at(s,(short)LOWORD(lp));
        if (i>=0) {
            NMLISTVIEW n={.iItem=-1,.iSubItem=i,.ptAction=view_point(lp)};
            notify_owner(s->hwnd,&n.hdr,LVN_COLUMNCLICK);
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(hwnd,&ps);
        RECT r;
        if (dc && GetClientRect(hwnd,&r)) {
            FillRect(dc,&r,GetSysColorBrush(COLOR_BTNFACE));
            HGDIOBJ font=select_control_font(dc,&s->face);
            int mode=SetBkMode(dc,TRANSPARENT);
            for (int i=0;i<s->ncols;++i) {
                struct column *c=column(s,i);
                r.right=r.left+c->width;
                RECT line={r.right-1,r.top,r.right,r.bottom};
                FillRect(dc,&line,GetSysColorBrush(COLOR_3DSHADOW));
                if (c->label && c->label!=LPSTR_TEXTCALLBACKW && c->width>10) {
                    RECT inner=r;
                    InflateRect(&inner,-5,0);
                    DrawTextW(dc,c->label,-1,&inner,DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
                }
                r.left=r.right;
            }
            SetBkMode(dc,mode);
            if (font && font!=HGDI_ERROR) SelectObject(dc,font);
        }
        EndPaint(hwnd,&ps);
        return 0;
    }
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static LRESULT list_message(struct list *s,UINT msg,WPARAM wp,LPARAM lp)
{
    HWND hwnd=s->hwnd;
    int i=(int)wp;
    LVITEMW *item=(LVITEMW *)lp;
    switch (msg) {
    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd,0,0);
        s->destroyed=TRUE;
        --s->refs;
        return 0;
    case WM_GETDLGCODE: return DLGC_WANTARROWS|DLGC_WANTCHARS;
    case WM_COMMAND:
        if (s->edit && (HWND)lp==s->edit) {
            if (HIWORD(wp)==EN_CHANGE) s->edit_changed=TRUE;
            if (HIWORD(wp)==EN_KILLFOCUS) end_label_edit(s,TRUE,FALSE);
            return 0;
        }
        break;
    case LVM_EDITLABELA:
    case LVM_EDITLABELW: return (LRESULT)begin_label_edit(s,i);
    case LVM_GETEDITCONTROL: return (LRESULT)s->edit;
    /* As in Windows v6 and Wine, this message submits the current text.
     * Only Escape explicitly discards a change. */
    case LVM_CANCELEDITLABEL: return end_label_edit(s,TRUE,TRUE);
    case WM_SIZE: update_header(s); return 0;
    case WM_SETREDRAW:
        s->redraw=!!wp;
        invalidate_list(s);
        return 0;
    case WM_SETFONT:
        s->face.font=(HFONT)wp;
        if (lp) update_header(s);
        return 0;
    case WM_GETFONT: return (LRESULT)s->face.font;
    case WM_NOTIFYFORMAT: return NFR_UNICODE;
    case WM_STYLECHANGED:
        if (i==GWL_STYLE) {
            s->style=(((STYLESTRUCT *)lp)->styleNew&~LVS_OWNERDATA)|(s->style&LVS_OWNERDATA);
            update_header(s);
        }
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(hwnd,&ps);
        if (dc) draw_list(s,dc);
        EndPaint(hwnd,&ps);
        return 0;
    }
    case WM_PRINTCLIENT: draw_list(s,(HDC)wp); return 0;
    case WM_MOUSEWHEEL:
        s->top=max(0,min(s->count-visible_rows(s),s->top-3*(short)HIWORD(wp)/WHEEL_DELTA));
        invalidate_list(s);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONUP: {
        LVHITTESTINFO hit={.pt=view_point(lp)};
        int index=hit_item(s,&hit,TRUE);
        if (msg==WM_LBUTTONDOWN) {
            SetFocus(hwnd);
            if (!s->destroyed) select_row(s,index);
        } else if (msg==WM_LBUTTONDBLCLK) {
            NMHDR hdr={0};
            notify_owner(hwnd,&hdr,NM_RELEASEDCAPTURE);
            if (!s->destroyed) send_click(hwnd,NM_DBLCLK,index,hit.iSubItem,hit.pt);
            activate_row(s,index,hit.iSubItem,hit.pt);
        } else send_click(hwnd,msg==WM_RBUTTONUP ? NM_RCLICK : NM_CLICK,index,hit.iSubItem,hit.pt);
        return 0;
    }
    case WM_KEYDOWN: {
        NMLVKEYDOWN n={.wVKey=wp};
        if (notify_owner(hwnd,&n.hdr,LVN_KEYDOWN) || s->destroyed || !s->count) return 0;
        int next=s->focus;
        if (wp==VK_UP) --next;
        else if (wp==VK_DOWN) ++next;
        else if (wp==VK_HOME) next=0;
        else if (wp==VK_END) next=s->count-1;
        else if (wp==VK_PRIOR) next-=visible_rows(s);
        else if (wp==VK_NEXT) next+=visible_rows(s);
        else if (wp==VK_RETURN) {
            NMHDR hdr={0};
            notify_owner(hwnd,&hdr,NM_RETURN);
            activate_row(s,s->focus,0,(POINT){-1,-1});
            return 0;
        } else break;
        select_row(s,max(0,min(s->count-1,next)));
        return 0;
    }
    case LVM_GETITEMCOUNT: return s->count;
    case LVM_INSERTITEMW:
    case LVM_INSERTITEMA: return insert_row(s,item,msg==LVM_INSERTITEMW);
    case LVM_SETITEMCOUNT: {
        if (i<0) return FALSE;
        if (!(s->style&LVS_OWNERDATA)) return TRUE;
        if (i!=s->count) {
            if (s->edit && s->edit_index>=i) {
                end_label_edit(s,FALSE,TRUE);
                if (s->destroyed) return FALSE;
                s->edit_index=-1;
            }
            UINT *next=i ? view_alloc((SIZE_T)i*sizeof(*next)) : NULL;
            if (i && !next) return FALSE;
            for (int j=0;j<min(i,s->count);++j) next[j]=s->states[j];
            view_free(s->states);
            s->states=next;
            s->count=i;
            if (s->focus>=i) s->focus=-1;
            if (s->mark>=i) s->mark=-1;
            s->top=min(s->top,max(0,i-visible_rows(s)));
            invalidate_list(s);
        }
        return TRUE;
    }
    case LVM_SETITEMTEXTW:
    case LVM_SETITEMTEXTA: {
        if (!item) return FALSE;
        LVITEMW tmp={.mask=LVIF_TEXT,.iSubItem=item->iSubItem,.pszText=item->pszText};
        if (!set_cell(row(s,i),&tmp,msg==LVM_SETITEMTEXTW)) return FALSE;
        invalidate_list(s);
        return TRUE;
    }
    case LVM_SETITEMW:
    case LVM_SETITEMA:
        if (!item || item->iItem<0 || item->iItem>=s->count) return FALSE;
        if ((item->mask&~LVIF_STATE) && !set_cell(row(s,item->iItem),item,msg==LVM_SETITEMW)) return FALSE;
        invalidate_list(s);
        return !(item->mask&LVIF_STATE) || set_state(s,item->iItem,item->state,item->stateMask);
    case LVM_GETITEMW:
    case LVM_GETITEMA: return item && read_cell(s,item,msg==LVM_GETITEMW);
    case LVM_GETITEMTEXTW:
    case LVM_GETITEMTEXTA: {
        if (!item || !item->pszText || item->cchTextMax<=0) return 0;
        LVITEMW tmp={.mask=LVIF_TEXT,.iItem=i,.iSubItem=item->iSubItem,.pszText=item->pszText,.cchTextMax=item->cchTextMax};
        if (!read_cell(s,&tmp,msg==LVM_GETITEMTEXTW)) return 0;
        if (msg==LVM_GETITEMTEXTW) return lstrlenW(tmp.pszText);
        int n=0;
        while (n<tmp.cchTextMax && ((char *)tmp.pszText)[n]) ++n;
        return n;
    }
    case LVM_DELETEITEM: {
        if (i<0 || i>=s->count) return FALSE;
        if (s->edit && s->edit_index==i) {
            struct list_item *original=row(s,i);
            end_label_edit(s,FALSE,TRUE);
            if (s->destroyed || i>=s->count || row(s,i)!=original) return FALSE;
            s->edit_index=-1;
        } else if (s->edit && s->edit_index>i) --s->edit_index;
        NMLISTVIEW n={.iItem=i,.lParam=data_at(s,i)};
        if (s->style&LVS_OWNERDATA) {
            for (int j=i+1;j<s->count;++j) s->states[j-1]=s->states[j];
        } else free_row(execute_DPA_DeletePtr(s->items,i));
        --s->count;
        if (s->focus==i) s->focus=-1; else if (s->focus>i) --s->focus;
        if (s->mark==i) s->mark=-1; else if (s->mark>i) --s->mark;
        invalidate_list(s);
        notify_owner(hwnd,&n.hdr,LVN_DELETEITEM);
        return TRUE;
    }
    case LVM_DELETEALLITEMS: {
        if (s->edit) end_label_edit(s,FALSE,TRUE);
        if (s->destroyed) return FALSE;
        s->edit_index=-1;
        NMLISTVIEW all={.iItem=-1};
        if (s->count && !notify_owner(hwnd,&all.hdr,LVN_DELETEALLITEMS) && !(s->style&LVS_OWNERDATA)) {
            for (int j=s->count-1;j>=0 && !s->destroyed;--j) {
                NMLISTVIEW n={.iItem=j,.lParam=data_at(s,j)};
                notify_owner(hwnd,&n.hdr,LVN_DELETEITEM);
            }
        }
        clear_rows(s);
        invalidate_list(s);
        return TRUE;
    }
    case LVM_GETITEMSTATE: return state_at(s,i)&lp;
    case LVM_SETITEMSTATE: return item && set_state(s,i,item->state,item->stateMask);
    case LVM_GETSELECTEDCOUNT: {
        int count=0;
        for (int j=0;j<s->count;++j) if (state_at(s,j)&LVIS_SELECTED) ++count;
        return count;
    }
    case LVM_GETNEXTITEM: {
        UINT mask=lp&(LVNI_SELECTED|LVNI_FOCUSED|LVNI_CUT|LVNI_DROPHILITED);
        int step=(lp&(LVNI_ABOVE|LVNI_TOLEFT)) ? -1 : 1;
        if (i < -1 || i>=s->count) return -1;
        for (int j=i+step;j>=0 && j<s->count;j+=step) if ((state_at(s,j)&mask)==mask) return j;
        return -1;
    }
    case LVM_GETSELECTIONMARK: return s->mark;
    case LVM_SETSELECTIONMARK: { int old=s->mark; s->mark=lp; return old; }
    case LVM_GETHOTITEM: return s->hot;
    case LVM_SETHOTITEM: { int old=s->hot; s->hot=i; return old; }
    case LVM_GETTOPINDEX: return s->top;
    case LVM_GETCOUNTPERPAGE: return visible_rows(s);
    case LVM_ENSUREVISIBLE: return ensure_row(s,i);
    case LVM_GETITEMRECT: return item_rect(s,i,-1,(RECT *)lp);
    case LVM_GETSUBITEMRECT: return lp && item_rect(s,i,((RECT *)lp)->top,(RECT *)lp);
    case LVM_HITTEST:
    case LVM_SUBITEMHITTEST: return lp ? hit_item(s,(void *)lp,msg==LVM_SUBITEMHITTEST) : -1;
    case LVM_GETHEADER: return (LRESULT)s->header;
    case LVM_INSERTCOLUMNA:
    case LVM_INSERTCOLUMNW: return insert_column(s,i,(void *)lp,msg==LVM_INSERTCOLUMNW,TRUE);
    case LVM_SETCOLUMNA:
    case LVM_SETCOLUMNW: return insert_column(s,i,(void *)lp,msg==LVM_SETCOLUMNW,FALSE)>=0;
    case LVM_GETCOLUMNA:
    case LVM_GETCOLUMNW: return get_column(s,i,(void *)lp,msg==LVM_GETCOLUMNW);
    case LVM_DELETECOLUMN:
        if (i<0 || i>=s->ncols) return FALSE;
        free_column(execute_DPA_DeletePtr(s->columns,i));
        --s->ncols;
        update_header(s);
        return TRUE;
    case LVM_GETCOLUMNWIDTH: return column(s,i) ? column(s,i)->width : 0;
    case LVM_SETCOLUMNWIDTH: {
        struct column *c=column(s,i);
        if (!c) return FALSE;
        int width=(short)LOWORD(lp);
        if (width<0) {
            RECT r;
            GetClientRect(hwnd,&r);
            width=max(r.right/max(s->ncols,1),1);
        }
        c->width=width;
        update_header(s);
        return TRUE;
    }
    case LVM_GETCOLUMNORDERARRAY:
    case LVM_SETCOLUMNORDERARRAY:
        if (!lp || i!=s->ncols) return FALSE;
        for (int j=0;j<i;++j) {
            if (msg==LVM_GETCOLUMNORDERARRAY) ((INT *)lp)[j]=column(s,j)->order;
            else column(s,j)->order=((INT *)lp)[j];
        }
        return TRUE;
    case LVM_GETIMAGELIST: return wp<3 ? (LRESULT)s->images[wp] : 0;
    case LVM_SETIMAGELIST: {
        if (wp>=3) return 0;
        HIMAGELIST old=s->images[wp];
        s->images[wp]=(HIMAGELIST)lp;
        invalidate_list(s);
        return (LRESULT)old;
    }
    case LVM_GETEXTENDEDLISTVIEWSTYLE: return s->ex;
    case LVM_SETEXTENDEDLISTVIEWSTYLE: {
        DWORD old=s->ex,mask=wp ? wp : MAXDWORD;
        s->ex=(old&~mask)|(lp&mask);
        invalidate_list(s);
        return old;
    }
    case LVM_GETUNICODEFORMAT: return s->unicode;
    case LVM_SETUNICODEFORMAT: { BOOL old=s->unicode; s->unicode=!!wp; return old; }
    case LVM_GETBKCOLOR: return s->bg;
    case LVM_GETTEXTCOLOR: return s->text;
    case LVM_GETTEXTBKCOLOR: return s->text_bg;
    case LVM_SETBKCOLOR: s->bg=lp; invalidate_list(s); return TRUE;
    case LVM_SETTEXTCOLOR: s->text=lp; invalidate_list(s); return TRUE;
    case LVM_SETTEXTBKCOLOR: s->text_bg=lp; invalidate_list(s); return TRUE;
    case LVM_REDRAWITEMS:
    case LVM_UPDATE: invalidate_list(s); return TRUE;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static LRESULT CALLBACK list_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    struct list *s=get_list(hwnd);
    if (msg==WM_CREATE) {
        s=view_alloc(sizeof(*s));
        if (!s) return -1;
        s->items=execute_DPA_Create(8);
        s->columns=execute_DPA_Create(4);
        if (!s->items || !s->columns) {
            if (s->items) execute_DPA_Destroy(s->items);
            if (s->columns) execute_DPA_Destroy(s->columns);
            view_free(s);
            return -1;
        }
        s->hwnd=hwnd;
        s->refs=1;
        s->bg=s->text=s->text_bg=CLR_DEFAULT;
        s->style=((CREATESTRUCTW *)lp)->style;
        s->focus=s->mark=s->hot=-1;
        s->unicode=s->redraw=TRUE;
        s->height=22;
        SetWindowLongPtrW(hwnd,0,(LONG_PTR)s);
        if ((s->style&LVS_TYPEMASK)==LVS_REPORT) {
            if (!register_view(WC_HEADERW,header_proc)) return -1;
            s->header=CreateWindowExW(0,WC_HEADERW,NULL,WS_CHILD|WS_VISIBLE|HDS_HORZ|HDS_BUTTONS,
                0,0,((CREATESTRUCTW *)lp)->cx,head_height(s),hwnd,NULL,GetModuleHandleW(L"comctl32.dll"),s);
        }
        return 0;
    }
    if (!s) return DefWindowProcW(hwnd,msg,wp,lp);
    ++s->refs;
    LRESULT result=list_message(s,msg,wp,lp);
    release_list(s);
    return result;
}

static void release_list(struct list *s)
{
    if (!--s->refs) {
        clear_rows(s);
        for (int i=0;i<s->ncols;++i) free_column(column(s,i));
        execute_DPA_Destroy(s->columns);
        execute_DPA_Destroy(s->items);
        release_control_font(&s->face);
        view_free(s);
    }
}

BOOL register_list_class(void) { return register_view(WC_LISTVIEWW,list_proc); }
