/* Classic tree control. HTREEITEM is stable across insertions, and a
 * caller-supplied handle is looked up in this tree before it is read. */
#include "classic-view.h"

struct node {
    struct node *parent,*prev,*next,*first,*last;
    WCHAR *label;
    UINT state;
    int image,selected_image,children;
    LPARAM data;
};
struct tree {
    struct node root,*selected,*drop,*first;
    struct control_font face;
    HIMAGELIST normal,state_images;
    HWND hwnd;
    UINT count,height,indent;
    DWORD style,extended;
    COLORREF text,bg,line;
    BOOL unicode,redraw,destroyed;
    int refs;
};

static struct node *next_node(struct node *n,BOOL visible)
{
    if (n->first && (!visible || (n->state&TVIS_EXPANDED))) return n->first;
    while (n && !n->next) n=n->parent;
    return n ? n->next : NULL;
}

static struct node *previous_visible(struct tree *s,struct node *n)
{
    if (n->prev) {
        n=n->prev;
        while (n->last && (n->state&TVIS_EXPANDED)) n=n->last;
        return n;
    }
    return n->parent==&s->root ? NULL : n->parent;
}

static struct node *find_node(struct tree *s,HTREEITEM item)
{
    if (!item || item==TVI_ROOT) return NULL;
    if ((HTREEITEM)s->selected==item) return s->selected;
    for (struct node *n=s->root.first;n;n=next_node(n,FALSE))
        if ((HTREEITEM)n==item) return n;
    return NULL;
}

static void tree_changed(struct tree *s)
{
    if (!s->destroyed && s->redraw) InvalidateRect(s->hwnd,NULL,FALSE);
}

static struct node *first_node(struct tree *s) { return s->first ? s->first : s->root.first; }

static void fill_node(TVITEMW *dest,struct node *n)
{
    if (!n) return;
    dest->mask=TVIF_HANDLE|TVIF_PARAM|TVIF_STATE|TVIF_IMAGE|TVIF_SELECTEDIMAGE|TVIF_CHILDREN;
    dest->hItem=(HTREEITEM)n;
    dest->state=n->state;
    dest->stateMask=~0u;
    dest->lParam=n->data;
    dest->iImage=n->image;
    dest->iSelectedImage=n->selected_image;
    dest->cChildren=n->first ? 1 : n->children;
}

static LRESULT tree_notify(struct tree *s,UINT code,UINT action,struct node *old,struct node *new_item)
{
    NMTREEVIEWW n={.action=action};
    fill_node(&n.itemOld,old);
    fill_node(&n.itemNew,new_item);
    return notify_owner(s->hwnd,&n.hdr,code);
}

static BOOL select_node(struct tree *s,struct node *n,UINT action)
{
    if (n==s->selected) return TRUE;
    if (tree_notify(s,TVN_SELCHANGINGW,action,s->selected,n) || s->destroyed ||
        (n && !find_node(s,(HTREEITEM)n))) return FALSE;
    struct node *old=s->selected;
    if (old) old->state&=~TVIS_SELECTED;
    s->selected=n;
    if (n) n->state|=TVIS_SELECTED;
    tree_changed(s);
    tree_notify(s,TVN_SELCHANGEDW,action,old,n);
    return TRUE;
}

static BOOL is_ancestor(struct node *parent,struct node *n)
{
    for (;n;n=n->parent) if (n==parent) return TRUE;
    return FALSE;
}

static BOOL expand_node(struct tree *s,struct node *n,UINT action,BOOL user)
{
    if (!n || (!n->first && !n->children)) return FALSE;
    BOOL open=!!(n->state&TVIS_EXPANDED);
    BOOL expand=(action&TVE_TOGGLE)==TVE_TOGGLE ? !open : !!(action&TVE_EXPAND);
    if (open==expand) return TRUE;
    action=expand ? TVE_EXPAND : TVE_COLLAPSE;
    BOOL notify=user || !(n->state&TVIS_EXPANDEDONCE);
    if (notify && (tree_notify(s,TVN_ITEMEXPANDINGW,action,NULL,n) || s->destroyed ||
                   !find_node(s,(HTREEITEM)n))) return FALSE;
    if (expand) n->state|=TVIS_EXPANDED|TVIS_EXPANDEDONCE;
    else {
        n->state&=~TVIS_EXPANDED;
        if (is_ancestor(n,s->first)) s->first=n;
        if (is_ancestor(n,s->selected)) select_node(s,n,TVC_UNKNOWN);
    }
    tree_changed(s);
    if (notify && !s->destroyed && find_node(s,(HTREEITEM)n))
        tree_notify(s,TVN_ITEMEXPANDEDW,action,NULL,n);
    return TRUE;
}

static BOOL update_node(struct node *n,const TVITEMW *item,BOOL wide)
{
    if ((item->mask&TVIF_TEXT) && !set_label(&n->label,item->pszText,wide)) return FALSE;
    if (item->mask&TVIF_STATE) n->state=(n->state&~item->stateMask)|(item->state&item->stateMask);
    if (item->mask&TVIF_IMAGE) n->image=item->iImage;
    if (item->mask&TVIF_SELECTEDIMAGE) n->selected_image=item->iSelectedImage;
    if (item->mask&TVIF_PARAM) n->data=item->lParam;
    if (item->mask&TVIF_CHILDREN) n->children=item->cChildren;
    return TRUE;
}

static BOOL read_node(struct tree *s,struct node *n,TVITEMW *item,BOOL wide)
{
    if (!n) return FALSE;
    if (item->mask&TVIF_PARAM) item->lParam=n->data;
    if (item->mask&TVIF_STATE) item->state=n->state;
    if (item->mask&TVIF_IMAGE) item->iImage=n->image;
    if (item->mask&TVIF_SELECTEDIMAGE) item->iSelectedImage=n->selected_image;
    if (item->mask&TVIF_CHILDREN) item->cChildren=n->first ? 1 : n->children;
    UINT ask=0;
    if (n->label==LPSTR_TEXTCALLBACKW) ask|=TVIF_TEXT;
    else if (item->mask&TVIF_TEXT) get_label(n->label,item->pszText,item->cchTextMax,wide);
    if (n->image==I_IMAGECALLBACK) ask|=TVIF_IMAGE;
    if (n->selected_image==I_IMAGECALLBACK) ask|=TVIF_SELECTEDIMAGE;
    if (n->children==I_CHILDRENCALLBACK && !n->first) ask|=TVIF_CHILDREN;
    ask&=item->mask;
    if (!ask) return TRUE;
    NMTVDISPINFOW disp={0};
    fill_node(&disp.item,n);
    disp.item.mask=ask;
    WCHAR *tmp=NULL;
    if ((ask&TVIF_TEXT) && item->cchTextMax>0) {
        disp.item.cchTextMax=item->cchTextMax;
        if (wide) disp.item.pszText=item->pszText;
        else disp.item.pszText=tmp=view_alloc((SIZE_T)item->cchTextMax*sizeof(WCHAR));
        if (!disp.item.pszText) return FALSE;
        disp.item.pszText[0]=0;
    }
    notify_owner(s->hwnd,&disp.hdr,TVN_GETDISPINFOW);
    if ((ask&TVIF_TEXT) && disp.item.pszText!=item->pszText)
        get_label(disp.item.pszText,item->pszText,item->cchTextMax,wide);
    if (ask&TVIF_IMAGE) item->iImage=disp.item.iImage;
    if (ask&TVIF_SELECTEDIMAGE) item->iSelectedImage=disp.item.iSelectedImage;
    if (ask&TVIF_CHILDREN) item->cChildren=disp.item.cChildren;
    BOOL ok=!s->destroyed && find_node(s,(HTREEITEM)n)!=NULL;
    if (ok && (disp.item.mask&TVIF_DI_SETITEM)) update_node(n,&disp.item,TRUE);
    view_free(tmp);
    return ok;
}

static LRESULT insert_node(struct tree *s,TVINSERTSTRUCTW *insert,BOOL wide)
{
    if (!insert) return 0;
    struct node *parent=(!insert->hParent || insert->hParent==TVI_ROOT) ? &s->root : find_node(s,insert->hParent);
    if (!parent) return 0;
    HTREEITEM after=insert->hInsertAfter;
    struct node *prev=parent->last;
    if (after==TVI_FIRST) prev=NULL;
    else if (after && after!=TVI_LAST && after!=TVI_SORT) {
        prev=find_node(s,after);
        if (!prev || prev->parent!=parent) return 0;
    }
    struct node *n=view_alloc(sizeof(*n));
    if (!n) return 0;
    n->image=n->selected_image=I_IMAGENONE;
    if (!update_node(n,&insert->item,wide)) { view_free(n); return 0; }
    if (after==TVI_SORT && n->label && n->label!=LPSTR_TEXTCALLBACKW) {
        prev=NULL;
        for (struct node *p=parent->first;p;p=p->next) {
            if (p->label && p->label!=LPSTR_TEXTCALLBACKW &&
                CompareStringOrdinal(p->label,-1,n->label,-1,TRUE)==CSTR_GREATER_THAN) break;
            prev=p;
        }
    }
    n->parent=parent;
    n->prev=prev;
    n->next=prev ? prev->next : parent->first;
    if (prev) prev->next=n; else parent->first=n;
    if (n->next) n->next->prev=n; else parent->last=n;
    ++s->count;
    if (n->state&TVIS_SELECTED) select_node(s,n,TVC_UNKNOWN);
    tree_changed(s);
    return (LRESULT)n;
}

/* Delete in postorder without borrowing stack space for every level. */
static void delete_branch(struct tree *s,struct node *branch)
{
    struct node *parent=branch->parent;
    if (branch->prev) branch->prev->next=branch->next; else parent->first=branch->next;
    if (branch->next) branch->next->prev=branch->prev; else parent->last=branch->prev;
    branch->next=NULL;
    if (is_ancestor(branch,s->selected)) s->selected=NULL;
    if (is_ancestor(branch,s->drop)) s->drop=NULL;
    if (is_ancestor(branch,s->first)) s->first=NULL;
    struct node *n=branch;
    while (n!=parent) {
        if (n->first) {
            struct node *child=n->first;
            n->first=child->next;
            n=child;
            continue;
        }
        struct node *up=n->parent;
        --s->count;
        if (!s->destroyed) tree_notify(s,TVN_DELETEITEMW,0,n,NULL);
        view_free(n->label);
        view_free(n);
        n=up;
    }
}

static int indent_x(struct tree *s,struct node *node)
{
    int x=0;
    for (struct node *p=node->parent;p && p!=&s->root;p=p->parent) x+=s->indent;
    if (s->style&(TVS_HASBUTTONS|TVS_LINESATROOT)) x+=s->indent;
    return x;
}

static BOOL node_rect(struct tree *s,struct node *node,RECT *rect,BOOL label)
{
    if (!node || !GetClientRect(s->hwnd,rect)) return FALSE;
    int y=0;
    for (struct node *n=first_node(s);n;n=next_node(n,TRUE),y+=s->height) {
        if (n!=node) continue;
        rect->top=y;
        rect->bottom=y+s->height;
        if (label) {
            rect->left=indent_x(s,n);
            int cx,cy;
            if (s->normal && ImageList_GetIconSize(s->normal,&cx,&cy)) rect->left+=cx+4;
            if (n->label && n->label!=LPSTR_TEXTCALLBACKW) {
                HDC dc=GetDC(s->hwnd);
                HGDIOBJ old=select_control_font(dc,&s->face);
                SIZE extent;
                if (GetTextExtentPoint32W(dc,n->label,lstrlenW(n->label),&extent))
                    rect->right=rect->left+extent.cx+6;
                if (old && old!=HGDI_ERROR) SelectObject(dc,old);
                ReleaseDC(s->hwnd,dc);
            }
        }
        return TRUE;
    }
    return FALSE;
}

static struct node *hit_node(struct tree *s,TVHITTESTINFO *hit)
{
    RECT r;
    hit->hItem=NULL;
    hit->flags=TVHT_NOWHERE;
    if (!GetClientRect(s->hwnd,&r) || !PtInRect(&r,hit->pt)) return NULL;
    int index=hit->pt.y/s->height;
    struct node *n=first_node(s);
    while (n && index--) n=next_node(n,TRUE);
    if (n) {
        int x=indent_x(s,n);
        hit->hItem=(HTREEITEM)n;
        hit->flags=hit->pt.x>=x ? TVHT_ONITEMLABEL :
            hit->pt.x>=x-(int)s->indent && (n->first||n->children) ? TVHT_ONITEMBUTTON : TVHT_ONITEMINDENT;
    }
    return n;
}

static struct node *navigate(struct tree *s,UINT code,HTREEITEM current)
{
    switch (code) {
    case TVGN_ROOT: return s->root.first;
    case TVGN_CARET: return s->selected;
    case TVGN_DROPHILITE: return s->drop;
    case TVGN_FIRSTVISIBLE: return first_node(s);
    case TVGN_LASTVISIBLE: {
        struct node *last=s->root.last;
        while (last && last->last && (last->state&TVIS_EXPANDED)) last=last->last;
        return last;
    }
    case TVGN_CHILD: if (!current || current==TVI_ROOT) return s->root.first;
    }
    struct node *n=find_node(s,current);
    if (!n) return NULL;
    switch (code) {
    case TVGN_CHILD: return n->first;
    case TVGN_NEXT: return n->next;
    case TVGN_PREVIOUS: return n->prev;
    case TVGN_PARENT: return n->parent==&s->root ? NULL : n->parent;
    case TVGN_NEXTVISIBLE: return next_node(n,TRUE);
    case TVGN_PREVIOUSVISIBLE: return previous_visible(s,n);
    default: return NULL;
    }
}

static void draw_tree(struct tree *s,HDC dc)
{
    RECT client;
    if (!dc || !s->redraw || !GetClientRect(s->hwnd,&client)) return;
    view_fill(dc,&client,s->bg,COLOR_WINDOW);
    HGDIOBJ font=select_control_font(dc,&s->face);
    COLORREF old=SetTextColor(dc,GetSysColor(COLOR_WINDOWTEXT));
    int mode=SetBkMode(dc,TRANSPARENT);
    int top=0;
    for (struct node *n=first_node(s);n && top<client.bottom && !s->destroyed;n=next_node(n,TRUE),top+=s->height) {
        WCHAR label[MAX_PATH];
        TVITEMW v={.mask=TVIF_TEXT|TVIF_IMAGE|TVIF_SELECTEDIMAGE|TVIF_CHILDREN,
                   .pszText=label,.cchTextMax=MAX_PATH,.hItem=(HTREEITEM)n};
        if (!read_node(s,n,&v,TRUE)) break;
        int x=indent_x(s,n);
        RECT rect={x+2,top,client.right,top+s->height};
        BOOL selected=s->selected==n;
        if (selected) FillRect(dc,&rect,GetSysColorBrush(COLOR_HIGHLIGHT));
        if (v.cChildren && (s->style&TVS_HASBUTTONS))
            view_arrow(dc,x-s->indent/2,top+s->height/2,n->state&TVIS_EXPANDED);
        int image=selected && v.iSelectedImage>=0 ? v.iSelectedImage : v.iImage;
        rect.left+=view_icon(dc,s->normal,image,&rect);
        SetTextColor(dc,selected ? GetSysColor(COLOR_HIGHLIGHTTEXT) :
                         (s->text==CLR_DEFAULT ? GetSysColor(COLOR_WINDOWTEXT) : s->text));
        if (label[0] && rect.right>rect.left)
            DrawTextW(dc,label,-1,&rect,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
    }
    SetBkMode(dc,mode);
    SetTextColor(dc,old);
    if (font && font!=HGDI_ERROR) SelectObject(dc,font);
}

static LRESULT tree_message(struct tree *s,UINT msg,WPARAM wp,LPARAM lp)
{
    HWND hwnd=s->hwnd;
    TVITEMW *item=(TVITEMW *)lp;
    struct node *n;
    switch (msg) {
    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd,0,0);
        s->destroyed=TRUE;
        --s->refs;
        return 0;
    case WM_GETDLGCODE: return DLGC_WANTARROWS|DLGC_WANTCHARS;
    case WM_SETREDRAW: s->redraw=!!wp; tree_changed(s); return 0;
    case WM_SETFONT: s->face.font=(HFONT)wp; if (lp) tree_changed(s); return 0;
    case WM_GETFONT: return (LRESULT)s->face.font;
    case WM_STYLECHANGED:
        if ((int)wp==GWL_STYLE) s->style=((STYLESTRUCT *)lp)->styleNew;
        tree_changed(s);
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(hwnd,&ps);
        if (dc) draw_tree(s,dc);
        EndPaint(hwnd,&ps);
        return 0;
    }
    case WM_PRINTCLIENT: draw_tree(s,(HDC)wp); return 0;
    case WM_NOTIFYFORMAT: return NFR_UNICODE;
    case WM_MOUSEWHEEL: {
        int steps=3*(short)HIWORD(wp)/WHEEL_DELTA;
        while (steps && first_node(s)) {
            n=steps>0 ? previous_visible(s,first_node(s)) : next_node(first_node(s),TRUE);
            if (!n) break;
            s->first=n;
            steps+=steps>0 ? -1 : 1;
        }
        tree_changed(s);
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONUP: {
        TVHITTESTINFO hit={.pt=view_point(lp)};
        n=hit_node(s,&hit);
        NMHDR hdr;
        UINT code=msg==WM_LBUTTONDOWN ? NM_CLICK : msg==WM_LBUTTONDBLCLK ? NM_DBLCLK : NM_RCLICK;
        if (notify_owner(hwnd,&hdr,code) || !n || s->destroyed || !find_node(s,hit.hItem)) return 0;
        if (msg==WM_LBUTTONDBLCLK || hit.flags==TVHT_ONITEMBUTTON) expand_node(s,n,TVE_TOGGLE,TRUE);
        else if (msg==WM_LBUTTONDOWN) {
            SetFocus(hwnd);
            if (!s->destroyed && find_node(s,hit.hItem)) select_node(s,n,TVC_BYMOUSE);
        }
        return 0;
    }
    case WM_KEYDOWN: {
        NMTVKEYDOWN key={.wVKey=wp};
        if (notify_owner(hwnd,&key.hdr,TVN_KEYDOWN) || s->destroyed) return 0;
        n=s->selected;
        if (!n || wp==VK_HOME) n=s->root.first;
        else if (wp==VK_END) n=navigate(s,TVGN_LASTVISIBLE,NULL);
        else if (wp==VK_UP) n=previous_visible(s,n);
        else if (wp==VK_DOWN) n=next_node(n,TRUE);
        else if (wp==VK_LEFT && !(n->state&TVIS_EXPANDED)) n=n->parent==&s->root ? NULL : n->parent;
        else if (wp==VK_RIGHT && (n->state&TVIS_EXPANDED)) n=n->first;
        else if (wp==VK_LEFT || wp==VK_RIGHT || wp==VK_ADD || wp==VK_SUBTRACT) {
            expand_node(s,n,(wp==VK_LEFT || wp==VK_SUBTRACT)?TVE_COLLAPSE:TVE_EXPAND,TRUE);
            return 0;
        } else break;
        if (n) select_node(s,n,TVC_BYKEYBOARD);
        return 0;
    }
    case TVM_GETCOUNT: return s->count;
    case TVM_INSERTITEMW:
    case TVM_INSERTITEMA: return insert_node(s,(void *)lp,msg==TVM_INSERTITEMW);
    case TVM_DELETEITEM:
        if (!lp || (HTREEITEM)lp==TVI_ROOT) {
            while (s->root.first) delete_branch(s,s->root.first);
        } else {
            n=find_node(s,(HTREEITEM)lp);
            if (!n) return FALSE;
            delete_branch(s,n);
        }
        tree_changed(s);
        return TRUE;
    case TVM_GETITEMW:
    case TVM_GETITEMA: return item && read_node(s,find_node(s,item->hItem),item,msg==TVM_GETITEMW);
    case TVM_SETITEMW:
    case TVM_SETITEMA: {
        if (!item || !(n=find_node(s,item->hItem)) || !update_node(n,item,msg==TVM_SETITEMW)) return FALSE;
        if ((item->mask&TVIF_STATE) && (item->stateMask&TVIS_SELECTED)) {
            if (item->state&TVIS_SELECTED) select_node(s,n,TVC_UNKNOWN);
            else if (n==s->selected) select_node(s,NULL,TVC_UNKNOWN);
        }
        tree_changed(s);
        return TRUE;
    }
    case TVM_GETITEMSTATE:
        n=find_node(s,(HTREEITEM)wp);
        return n ? (n->state&lp) : 0;
    case TVM_GETNEXTITEM: return (LRESULT)navigate(s,wp,(HTREEITEM)lp);
    case TVM_EXPAND: return expand_node(s,find_node(s,(HTREEITEM)lp),wp,FALSE);
    case TVM_SELECTITEM:
        n=find_node(s,(HTREEITEM)lp);
        if (lp && !n) return FALSE;
        if (wp==TVGN_CARET) return select_node(s,n,TVC_UNKNOWN);
        if (wp==TVGN_DROPHILITE) s->drop=n;
        else if (wp==TVGN_FIRSTVISIBLE) s->first=n;
        else return FALSE;
        tree_changed(s);
        return TRUE;
    case TVM_ENSUREVISIBLE: {
        n=find_node(s,(HTREEITEM)lp);
        if (!n) return FALSE;
        BOOL expanded=FALSE;
        for (struct node *p=n->parent;p && p!=&s->root;p=p->parent) {
            if (!(p->state&TVIS_EXPANDED)) {
                expanded|=expand_node(s,p,TVE_EXPAND,FALSE);
                if (s->destroyed || !find_node(s,(HTREEITEM)lp)) return FALSE;
            }
        }
        RECT r,client;
        if (!node_rect(s,n,&r,FALSE) || !GetClientRect(hwnd,&client) || r.bottom>client.bottom) s->first=n;
        tree_changed(s);
        return expanded;
    }
    case TVM_GETITEMRECT: return lp && node_rect(s,find_node(s,*(HTREEITEM *)lp),(RECT *)lp,wp!=0);
    case TVM_HITTEST: return lp ? (LRESULT)hit_node(s,(void *)lp) : 0;
    case TVM_GETVISIBLECOUNT: { RECT r; return GetClientRect(hwnd,&r) ? r.bottom/s->height : 0; }
    case TVM_GETIMAGELIST: return (LRESULT)(wp==TVSIL_STATE ? s->state_images : s->normal);
    case TVM_SETIMAGELIST: {
        HIMAGELIST *slot=wp==TVSIL_STATE ? &s->state_images : &s->normal, old=*slot;
        *slot=(HIMAGELIST)lp;
        tree_changed(s);
        return (LRESULT)old;
    }
    case TVM_GETITEMHEIGHT: return s->height;
    case TVM_SETITEMHEIGHT: {
        int old=s->height;
        s->height=(int)wp<1 ? 22 : wp;
        tree_changed(s);
        return old;
    }
    case TVM_GETINDENT: return s->indent;
    case TVM_SETINDENT: s->indent=max((int)wp,1); tree_changed(s); return 0;
    case TVM_GETUNICODEFORMAT: return s->unicode;
    case TVM_SETUNICODEFORMAT: { BOOL old=s->unicode; s->unicode=!!wp; return old; }
    case TVM_GETEXTENDEDSTYLE: return s->extended;
    case TVM_SETEXTENDEDSTYLE: s->extended=(s->extended&~wp)|(wp&lp); tree_changed(s); return S_OK;
    case TVM_GETBKCOLOR: return s->bg;
    case TVM_GETTEXTCOLOR: return s->text;
    case TVM_GETLINECOLOR: return s->line;
    case TVM_SETBKCOLOR:
    case TVM_SETTEXTCOLOR:
    case TVM_SETLINECOLOR: {
        COLORREF *slot=msg==TVM_SETBKCOLOR ? &s->bg : msg==TVM_SETTEXTCOLOR ? &s->text : &s->line;
        COLORREF old=*slot;
        *slot=lp;
        tree_changed(s);
        return old;
    }
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static LRESULT CALLBACK tree_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    struct tree *s=(void *)GetWindowLongPtrW(hwnd,0);
    if (msg==WM_CREATE) {
        s=view_alloc(sizeof(*s));
        if (!s) return -1;
        s->hwnd=hwnd;
        s->refs=1;
        s->style=((CREATESTRUCTW *)lp)->style;
        s->bg=s->line=s->text=CLR_DEFAULT;
        s->unicode=s->redraw=TRUE;
        s->height=22;
        s->indent=16;
        SetWindowLongPtrW(hwnd,0,(LONG_PTR)s);
        return 0;
    }
    if (!s) return DefWindowProcW(hwnd,msg,wp,lp);
    ++s->refs;
    LRESULT result=tree_message(s,msg,wp,lp);
    if (!--s->refs) {
        while (s->root.first) delete_branch(s,s->root.first);
        release_control_font(&s->face);
        view_free(s);
    }
    return result;
}

BOOL register_tree_class(void) { return register_view(WC_TREEVIEWW,tree_proc); }
