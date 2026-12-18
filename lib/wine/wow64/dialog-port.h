/* Guest-side window and dialog adapters for the browser display driver. */
#define TRACE_ON(channel) 0
#define dump_winpos_flags(flags) ((void)0)
#define GET_LONG(p) (*(const LONG *)(p))
HWND WINAPI CreateDialogIndirectParamAorW(HINSTANCE,LPCVOID,HWND,DLGPROC,LPARAM,DWORD);
#include "wine-dialog.inc"

struct dialog_control {
    RECT rect;
    UINT id;
    BOOL button,edit,checked;
    HWND hwnd,parent;
    DWORD style,ex_style;
    WCHAR *text;
};
static void paint_control(const struct dialog_control *);
typedef struct dialog_info {
    struct dialog_info *next;
    HWND hwnd,modal_owner;
    DLGPROC proc;
    INT_PTR idResult;
    unsigned flags,count,pressed,default_id,buttons;
    int xBaseUnit,yBaseUnit; HFONT hUserFont;
    struct dialog_control controls[];
} DIALOGINFO;
static DIALOGINFO *dialogs;
static DIALOGINFO *DIALOG_get_info(HWND hwnd,BOOL create)
{
    for(DIALOGINFO *d=dialogs;d;d=d->next) if(d->hwnd==hwnd)return d;
    return NULL;
}
__declspec(dllimport) BOOL DisplayResizeDC(HDC,int,int);
#define SWP_NOCLIENTMOVE 0x1000
#define SWP_NOCLIENTSIZE 0x0800
#define SWP_STATECHANGED 0x8000
static BOOL set_window_pos(WINDOWPOS *pos,int parent_x,int parent_y)
{
    HWND hwnd=pos->hwnd;
    if(pos->flags&SWP_HIDEWINDOW) return GuiRequest(hwnd,GUI_HIDE,0,NULL);
    if ((pos->flags&SWP_NOSIZE) && ((pos->flags&SWP_NOMOVE) || DIALOG_get_info(hwnd,FALSE)) &&
        !(pos->flags&SWP_FRAMECHANGED)) {
        if (!IsWindow(hwnd)) return FALSE;
        if (pos->flags&SWP_SHOWWINDOW) GuiRequest(hwnd,GUI_SHOW,0,NULL);
        if (!(pos->flags&SWP_NOACTIVATE) && !(pos->flags&SWP_NOZORDER))
            return SetForegroundWindow(hwnd);
        return TRUE;
    }
    WNDPROC proc=window_procedure(hwnd);
    if(!proc)return FALSE;
    if(!(pos->flags&SWP_NOSENDCHANGING))proc(hwnd,WM_WINDOWPOSCHANGING,0,(LPARAM)pos);
    RECT outer;
    if (pos->hwnd!=hwnd || !GetWindowRect(hwnd,&outer)) return FALSE;
    /* WINDOWPOS and the child WM_NCCALCSIZE rectangles use the parent's
     * client space. GetWindowRect always returns screen coordinates. */
    if ((GetWindowLongW(hwnd,GWL_STYLE)&(WS_CHILD|WS_POPUP))==WS_CHILD) {
        HWND parent=GetParent(hwnd);
        POINT origin={outer.left,outer.top};
        if (!parent || !ScreenToClient(parent,&origin)) return FALSE;
        OffsetRect(&outer,origin.x-outer.left,origin.y-outer.top);
    }
    if (pos->flags&SWP_NOMOVE) { pos->x=outer.left; pos->y=outer.top; }
    if (pos->flags&SWP_NOSIZE) { pos->cx=outer.right-outer.left; pos->cy=outer.bottom-outer.top; }
    if (pos->x<SHRT_MIN || pos->x>SHRT_MAX || pos->y<SHRT_MIN || pos->y>SHRT_MAX ||
        (UINT)pos->cx>8192 || (UINT)pos->cy>8192) return FALSE;
    BOOL move=pos->x!=outer.left || pos->y!=outer.top;
    BOOL resize=pos->cx!=outer.right-outer.left || pos->cy!=outer.bottom-outer.top;
    const BOOL frame=resize || (pos->flags&SWP_FRAMECHANGED);
    if (!move) pos->flags|=SWP_NOMOVE;
    if (!resize) pos->flags|=SWP_NOSIZE;
    if (move || frame) {
        /* Keep the browser surface, USER rectangles and DC in the same
         * coordinate space across borderless and decorated window changes. */
        unsigned commit[8]={pos->x,pos->y,pos->cx,pos->cy},checked[8];
        if (frame && !calculate_frame(hwnd,proc,&outer,pos,commit,&move,&resize)) return FALSE;
        for (int i=0;i<8;i++) checked[i]=commit[i];
        if (!GuiRequest(hwnd,GUI_WINDOW_POSITION,
                frame ? WINDOW_POSITION_VALIDATE_FRAME : WINDOW_POSITION_VALIDATE,checked)) return FALSE;
        /* A collapsed child has an empty client. Keep the backing DC until
         * the next non-empty layout, as in the 64-bit position path. */
        if (resize && checked[2] && checked[3] &&
            !DisplayResizeDC(DisplayWindowDC(hwnd),checked[2],checked[3])) return FALSE;
        if (!GuiRequest(hwnd,GUI_WINDOW_POSITION,
                frame ? WINDOW_POSITION_COMMIT_FRAME : WINDOW_POSITION_COMMIT,commit)) return FALSE;
    }
    if ((pos->flags&SWP_SHOWWINDOW) && !GuiRequest(hwnd,GUI_SHOW,0,NULL)) return FALSE;
    if (!move) pos->flags|=SWP_NOCLIENTMOVE;
    if (!resize) pos->flags|=SWP_NOCLIENTSIZE;
    if ((proc=window_procedure(hwnd))) proc(hwnd,WM_WINDOWPOSCHANGED,0,(LPARAM)pos);
    if(!(pos->flags&SWP_NOREDRAW))InvalidateRect(hwnd,NULL,TRUE);
    return TRUE;
}
#define is_broadcast(h) ((h)==HWND_BROADCAST)
#define RtlSetLastWin32Error SetLastError
#define get_full_window_handle(h) (h)
#define map_dpi_winpos(pos) ((void)0) /* single 96 DPI display */
#define is_current_thread_window(h) (window_procedure(h)!=NULL)
#define NtUserMessageCall(...) FALSE
#define send_message(...) FALSE
#define NtUserSetWindowPos SetWindowPos
#define NtUserMoveWindow MoveWindow
#include "wine-window-pos.inc"

#define GetWindowLongW(hwnd,index) window_style(hwnd)
#include "wine-is-zoomed.inc"
#undef send_message
#define send_message SendMessageA
#define is_iconic(h) (window_style(h)&WS_MINIMIZE)
#define is_zoomed IsZoomed
static BOOL parent_client_rect(HWND hwnd,RECT *rect)
{
    POINT origin={0};
    if (!GetClientRect(hwnd,rect) || !ClientToScreen(hwnd,&origin)) return FALSE;
    if ((window_style(hwnd)&(WS_CHILD|WS_POPUP))==WS_CHILD &&
        !ScreenToClient(GetParent(hwnd),&origin)) return FALSE;
    rect->left=origin.x; rect->top=origin.y;
    rect->right+=origin.x; rect->bottom+=origin.y;
    return TRUE;
}
#define get_client_rect_rel(h,coords,r,dpi) parent_client_rect(h,r)
#include "wine-pos-changed.inc"
#undef get_client_rect_rel

#define DF_END 1
#undef GetWindowLongPtrA
static HWND window_owner(HWND hwnd) {
    unsigned reply[4];return GuiRequest(hwnd,GUI_GET_OWNER,0,reply)?(HWND)reply[0]:NULL;
}
#define GetWindowLongPtrA(h,i) ((LONG_PTR)window_owner(h))
static BOOL restore_modal_owner(DIALOGINFO *d)
{
    if (!d->modal_owner) return FALSE;
    HWND owner=d->modal_owner;
    d->modal_owner=NULL;
    return EnableWindow(owner,TRUE);
}
#define NtUserEnableWindow(h,on) restore_modal_owner(dlgInfo)
#define IsChild(parent,h) FALSE /* controls share their dialog's surface */
static void activate(HWND h){if(window_procedure(h))focus_window(h,FALSE);}
#define NtUserSetFocus activate
#define GetActiveWindow GetFocus
#define NtUserSetForegroundWindow activate
#define NtUserActivateOtherWindow(h) ((void)0)
#include "wine-end-dialog.inc"

static LRESULT CALLBACK dialog_proc(HWND h,UINT msg,WPARAM w,LPARAM l)
{
    DIALOGINFO *d=DIALOG_get_info(h,FALSE);
    if(!d)return DefWindowProcW(h,msg,w,l);
    if(msg==WM_PAINT){unsigned reply[4];GuiRequest(h,GUI_BEGIN_PAINT,0,reply);return 0;}
    if(msg==WM_LBUTTONDOWN || msg==WM_LBUTTONUP){
        UINT hit=0;
        for(UINT i=0;i<d->count;i++){
            RECT r=d->controls[i].rect;
            int x=(short)LOWORD(l),y=(short)HIWORD(l);
            if(d->controls[i].button && (d->controls[i].style&(WS_VISIBLE|WS_DISABLED))==WS_VISIBLE &&
               x>=r.left && x<r.right && y>=r.top && y<r.bottom) hit=i+1;
        }
        if(msg==WM_LBUTTONDOWN)d->pressed=hit;
        else if(hit && hit==d->pressed){
            struct dialog_control *c=d->controls+hit-1;
            d->pressed=0;
            if ((c->style&BS_TYPEMASK)==BS_AUTOCHECKBOX) { c->checked=!c->checked; paint_control(c); }
            return dialog_proc(h,WM_COMMAND,c->id,(LPARAM)c->hwnd);
        }
        return 0;
    }
    if(msg==WM_KEYDOWN && (w==VK_ESCAPE || w==VK_RETURN))
        return dialog_proc(h,WM_COMMAND,w==VK_ESCAPE?IDCANCEL:(d->default_id?d->default_id:IDOK),0);
    if(msg==WM_CLOSE)return dialog_proc(h,WM_COMMAND,IDCANCEL,0);
    if(msg==WM_COMMAND && w==IDCANCEL && d->default_id && d->default_id!=IDCANCEL) {
        BOOL has_cancel=FALSE;
        for(UINT i=0;i<d->count;i++)if(d->controls[i].id==IDCANCEL)has_cancel=TRUE;
        /* A single dismiss button may use an application-defined command ID. */
        if(!has_cancel && d->buttons==1 && d->default_id!=IDOK) w=d->default_id;
    }
    if(msg==WM_NCDESTROY) {
        DIALOGINFO **link=&dialogs;
        while(*link && *link!=d)link=&(*link)->next;
        if(*link)*link=d->next;
        restore_modal_owner(d);
        INT_PTR result=d->proc?d->proc(h,msg,w,l):0;
        for (UINT i=0;i<d->count;++i)
            if (d->controls[i].text) HeapFree(GetProcessHeap(),0,d->controls[i].text);
        HeapFree(GetProcessHeap(),0,d);
        return result;
    }
    INT_PTR result=d->proc?d->proc(h,msg,w,l):0;
    if(!result && msg==WM_COMMAND && (w==IDCANCEL || w==IDOK) && DIALOG_get_info(h,FALSE)==d && !(d->flags&DF_END))
        return EndDialog(h,w);
    return result;
}

static struct dialog_control *lookup_control(HWND hwnd)
{
    for(DIALOGINFO *d=dialogs;d;d=d->next)
        for(UINT i=0;i<d->count;i++)if(d->controls[i].hwnd==hwnd)return d->controls+i;
    return NULL;
}
static void paint_control(const struct dialog_control *c)
{
    int kind=(c->button?1:0)|(c->edit?2:0)|((c->style&WS_DISABLED)?4:0)|
             ((c->style&WS_VISIBLE)?0:8);
    if (c->button && ((c->style&BS_TYPEMASK)==BS_CHECKBOX ||
        (c->style&BS_TYPEMASK)==BS_AUTOCHECKBOX)) kind|=16|(c->checked?32:0);
    if (c->ex_style&WS_EX_CLIENTEDGE) kind|=64;
    if (c->edit && (c->style&ES_READONLY)) kind|=128;
    if (c->button && (c->style&BS_TYPEMASK)==BS_DEFPUSHBUTTON) kind|=256;
    int fields[]={c->rect.left,c->rect.top,c->rect.right-c->rect.left,c->rect.bottom-c->rect.top,
        kind,(int)c->id,(int)c->text};
    GuiRequest(c->parent,GUI_DIALOG_CONTROL,(UINT)fields,NULL);
}
static BOOL control_text(struct dialog_control *c,const WCHAR *text)
{
    WCHAR *copy=NULL;
    if (text && !IS_INTRESOURCE(text)) {
        DWORD len=lstrlenW(text)+1;
        if (!(copy=HeapAlloc(GetProcessHeap(),0,len*sizeof(*copy)))) return FALSE;
        for (DWORD i=0;i<len;i++) copy[i]=text[i];
    }
    if (c->text) HeapFree(GetProcessHeap(),0,c->text);
    c->text=copy;
    paint_control(c);
    return TRUE;
}
HWND WINAPI GetDlgItem(HWND hwnd,int id)
{
    DIALOGINFO *d=DIALOG_get_info(hwnd,FALSE);
    if (d) for (UINT i=0;i<d->count;++i) if (d->controls[i].id==(UINT)id) return d->controls[i].hwnd;
    for (HWND child=GetWindow(hwnd,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
        if (GetDlgCtrlID(child)==id) return child;
    return NULL;
}
BOOL WINAPI IsWindow(HWND hwnd)
{
    return hwnd && GuiRequest(hwnd,GUI_IS_WINDOW,0,NULL);
}
BOOL WINAPI EnableWindow(HWND hwnd,BOOL enable)
{
    struct dialog_control *c=lookup_control(hwnd);
    if (c) {
        BOOL previous=!!(c->style&WS_DISABLED);
        if (enable) c->style&=~WS_DISABLED; else c->style|=WS_DISABLED;
        paint_control(c);
        return previous;
    }
    unsigned result[4];
    if (!enable) SendMessageW(hwnd,WM_CANCELMODE,0,0);
    if (!GuiRequest(hwnd,GUI_ENABLE_WINDOW,!!enable,result)) return FALSE;
    if (!!result[0]==!!enable) SendMessageW(hwnd,WM_ENABLE,!!enable,0);
    return !!result[0];
}
static LRESULT CALLBACK control_proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    struct dialog_control *c=lookup_control(hwnd);
    if(!c)return 0;
    if (msg==WM_SETTEXT) return control_text(c,(WCHAR *)l);
    if (msg==WM_GETTEXTLENGTH) return c->text ? lstrlenW(c->text) : 0;
    if (msg==WM_GETTEXT && w && l) {
        WCHAR *out=(WCHAR *)l;
        DWORD n=0;
        while (n<w-1 && c->text && c->text[n]) { out[n]=c->text[n]; n++; }
        out[n]=0;
        return n;
    }
    if (msg==BM_GETCHECK) return c->checked;
    if (msg==BM_SETCHECK) { c->checked=!!w; paint_control(c); return 0; }
    if(msg==WM_GETDLGCODE && c->button)
        return DLGC_BUTTON|((c->style&BS_TYPEMASK)==BS_DEFPUSHBUTTON?DLGC_DEFPUSHBUTTON:DLGC_UNDEFPUSHBUTTON);
    if (msg==BM_SETSTYLE) {
        c->style=(c->style&~BS_TYPEMASK)|(w&BS_TYPEMASK);
        if (l) paint_control(c);
    }
    return 0;
}
static HWND create_control_w(DWORD ex,LPCWSTR cls,LPCWSTR label,DWORD style,int x,int y,int w,int height,
                             HWND parent,HMENU id,HINSTANCE inst,void *data)
{
    DIALOGINFO *d=DIALOG_get_info(parent,FALSE);
    if(!d || IS_INTRESOURCE(cls))return NULL;
    static ATOM button_atom,static_atom,edit_atom;
    BOOL button=(cls[0]|32)=='b' && lstrlenW(cls)==6;
    BOOL edit=(cls[0]|32)=='e' && lstrlenW(cls)==4;
    if(!button && !edit && !((cls[0]|32)=='s' && lstrlenW(cls)==6))return NULL;
    ATOM *atom=button?&button_atom:edit?&edit_atom:&static_atom;
    if(!*atom)*atom=RegisterDisplayClass(cls,control_proc);
    unsigned reply[4];
    if(!*atom || !GuiRequest(parent,GUI_CREATE_CHILD,MAKELONG(*atom,(UINT_PTR)id),reply))return NULL;
    HWND child=(HWND)reply[0];
    struct dialog_control *c=d->controls+d->count++;
    *c=(struct dialog_control){{x,y,x+w,y+height},(UINT)id,button,edit,FALSE,child,parent,style,ex};
    if(button && (style&BS_TYPEMASK)<=BS_DEFPUSHBUTTON){
        d->buttons++;
        if(!d->default_id || (style&BS_TYPEMASK)==BS_DEFPUSHBUTTON)d->default_id=(UINT)id;
    }
    if (!control_text(c,label)) return NULL;
    return child;
}
static HWND create_control_a(DWORD ex,LPCSTR cls,LPCSTR label,DWORD style,int x,int y,int w,int height,
                             HWND parent,HMENU id,HINSTANCE inst,void *data)
{
    WCHAR name[32];WCHAR *text=NULL;
    if(IS_INTRESOURCE(cls) || !MultiByteToWideChar(CP_ACP,0,cls,-1,name,32))return NULL;
    if(!IS_INTRESOURCE(label) && (BYTE)label[0]!=0xff){
        int n=MultiByteToWideChar(CP_ACP,0,label,-1,NULL,0);
        if(!n || !(text=HeapAlloc(GetProcessHeap(),0,n*sizeof(*text))))return NULL;
        MultiByteToWideChar(CP_ACP,0,label,-1,text,n);
    }
    HWND child=create_control_w(ex,name,text,style,x,y,w,height,parent,id,inst,data);
    if(text)HeapFree(GetProcessHeap(),0,text);
    return child;
}
#define CreateWindowExW create_control_w
#define CreateWindowExA create_control_a
#define SendMessageW control_proc
#undef GetWindowLongPtrA
#define GetWindowLongPtrA(h,index) (lookup_control(h)->id)
#include "wine-dialog-controls.inc"
#undef CreateWindowExW
#undef CreateWindowExA
#undef SendMessageW
static HWND create_dialog32(HINSTANCE inst,LPCVOID resource,HWND owner,DLGPROC proc,LPARAM param,DWORD flags,HWND modal_owner)
{
    DLG_TEMPLATE tpl;
    const WORD *p=(const WORD *)DIALOG_ParseTemplate32(resource,&tpl);
    static const WCHAR cls[]=L"#32770";
    static ATOM atom;
    if(!atom)atom=RegisterDisplayClass(cls,dialog_proc);
    DIALOGINFO *d=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*d)+tpl.nbItems*sizeof(*d->controls));
    if(!d)return NULL;
    if(!atom){HeapFree(GetProcessHeap(),0,d);return NULL;}
    BOOL center=(tpl.style&DS_CENTER) || tpl.x==(SHORT)0x8000;
    HWND h=(HWND)SurfaceOpen(tpl.caption,2*tpl.cx,2*tpl.cy,cls,NULL,tpl.style,tpl.exStyle,owner,
                             center ? CW_USEDEFAULT : 2*tpl.x,center ? CW_USEDEFAULT : 2*tpl.y);
    if(!h || !GuiRequest(h,GUI_RECORD_WINDOW_FRAME,0,NULL) || !DisplayDC(h,2*tpl.cx,2*tpl.cy,NULL)){
        if(h)GuiRequest(h,GUI_RELEASE_WINDOW,0,NULL);
        HeapFree(GetProcessHeap(),0,d);return NULL;
    }
    GuiRequest(h,GUI_WINDOW_STYLE,tpl.style,NULL);
    d->hwnd=h;d->proc=proc;d->next=dialogs;dialogs=d;
    d->xBaseUnit=8;d->yBaseUnit=16;
    if(!DIALOG_CreateControls32(h,(LPCSTR)p,&tpl,inst,!flags)){
        DestroyWindow(h);return NULL;
    }
    d->modal_owner=modal_owner;
    if(proc)proc(h,WM_INITDIALOG,0,param);
    if (!DIALOG_get_info(h,FALSE)) return NULL;
    if (!(d->flags&DF_END)) {
        GuiRequest(h,GUI_SHOW,0,NULL);
        focus_window(h,FALSE);
    }
    return h;
}

HWND WINAPI CreateDialogIndirectParamAorW(HINSTANCE inst,LPCVOID resource,HWND owner,DLGPROC proc,LPARAM param,DWORD flags)
{
    return create_dialog32(inst,resource,owner,proc,param,flags,NULL);
}

/* The template and modal message loop are Wine's. Compact controls
 * live on the dialog surface and receive input through dialog_proc. */
static HWND DIALOG_CreateIndirect(HINSTANCE inst,const void *resource,HWND owner,DLGPROC proc,
                                  LPARAM param,BOOL unicode,HWND *modal_owner)
{
    if (owner && !IsWindow(owner)) return NULL;
    if (owner && EnableWindow(owner,FALSE)) *modal_owner=NULL;
    HWND hwnd=create_dialog32(inst,resource,owner,proc,param,unicode ? 0 : 2,*modal_owner);
    if (!hwnd && *modal_owner) EnableWindow(*modal_owner,TRUE);
    return hwnd;
}
BOOL WINAPI IsDialogMessageW(HWND hwnd,MSG *msg)
{
    if (!msg || msg->message!=WM_KEYDOWN || (msg->wParam!=VK_RETURN && msg->wParam!=VK_ESCAPE)) return FALSE;
    struct dialog_control *c=lookup_control(msg->hwnd);
    if (msg->hwnd!=hwnd && (!c || c->parent!=hwnd)) return FALSE;
    dialog_proc(hwnd,msg->message,msg->wParam,msg->lParam);
    return TRUE;
}
#define NtUserShowWindow ShowWindow
#define NtUserPostQuitMessage PostQuitMessage
#define NtUserDestroyWindow DestroyWindow
#define NtUserNotifyWinEvent(event,hwnd,object,child) ((void)0)
#include "wine-modal32.inc"
