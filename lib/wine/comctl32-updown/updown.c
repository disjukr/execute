/*
 * Scoped browser guest UpDown. Range, hit testing and notifications adapted
 * from Wine dlls/comctl32/updown.c and commctrl.c (LGPL-2.1-or-later).
 * Wine copyrights: Eric Kohl, Dimitrie O. Paun, Nikolay Sivov et al.
 * Not the pristine Wine implementation or a public desktop replacement.
 */
#include <windows.h>
#include <commctrl.h>

#define CONTROL_STYLE (WS_CHILD|WS_VISIBLE|UDS_HORZ)
#define REQUIRED_STYLE (WS_CHILD|UDS_HORZ)

struct spin {
    struct spin *next;
    HWND hwnd,parent;
    DWORD tid,refs;
    INT min,max,pos;
};

static struct spin *controls;
static CRITICAL_SECTION lock={.LockCount=-1};
static ATOM spin_class;

static BOOL supported_style(DWORD s)
{
    return (s&REQUIRED_STYLE)==REQUIRED_STYLE && !(s&~CONTROL_STYLE);
}

static struct spin *hold(HWND hwnd)
{
    struct spin *s;
    DWORD tid=GetCurrentThreadId();
    EnterCriticalSection(&lock);
    for (s=controls;s && (s->hwnd!=hwnd || s->tid!=tid);s=s->next) {}
    if (s && s->refs!=MAXDWORD) ++s->refs;
    else s=NULL;
    LeaveCriticalSection(&lock);
    return s;
}

static void release(struct spin *s)
{
    EnterCriticalSection(&lock);
    BOOL last=!--s->refs;
    LeaveCriticalSection(&lock);
    if (last) HeapFree(GetProcessHeap(),0,s);
}

static void detach(struct spin *s)
{
    EnterCriticalSection(&lock);
    struct spin **link=&controls;
    while (*link && *link!=s) link=&(*link)->next;
    const BOOL linked=*link==s;
    if (linked) *link=s->next;
    LeaveCriticalSection(&lock);
    if (linked) release(s);
}

static BOOL still_attached(struct spin *s)
{
    struct spin *current=hold(s->hwnd);
    const BOOL same=current==s;
    if (current) release(current);
    return same;
}

static INT clamp(const struct spin *s, LONGLONG value)
{
    const INT lo=s->min<s->max?s->min:s->max,hi=s->min>s->max?s->min:s->max;
    return value<lo ? lo : value>hi ? hi : (INT)value;
}

static INT set_pos(struct spin *s, INT value)
{
    const INT prior=clamp(s,s->pos);
    s->pos=clamp(s,value);
    return prior;
}

/* Like Wine, the left arrow decrements, the right increments. An odd-width
 * middle column is in neither button. Both paint and input use these boxes. */
static RECT half(RECT client, BOOL right)
{
    const INT w=(client.right-client.left)/2;
    if (right) client.left=client.right-w;
    else client.right=client.left+w;
    return client;
}

static BOOL in(RECT rect, INT x, INT y)
{
    return x>=rect.left && x<rect.right && y>=rect.top && y<rect.bottom;
}

static BOOL draw_half(HDC hdc,RECT box,BOOL right,HBRUSH edge,HBRUSH face,HBRUSH ink)
{
    const INT w=box.right-box.left,h=box.bottom-box.top;
    if (!w || !h) return TRUE;
    if (!FillRect(hdc,&box,edge)) return FALSE;
    if (w<=2 || h<=2) return TRUE;
    RECT center={box.left+1,box.top+1,box.right-1,box.bottom-1};
    if (!FillRect(hdc,&center,face)) return FALSE;
    INT r=w/4;
    if (r>h/3) r=h/3;
    if (r>4) r=4;
    const INT x=box.left+w/2,y=box.top+h/2;
    for (INT i=0;i<r;++i) {
        const INT col=x+(right ? i : -i),spread=r-1-i;
        RECT arrow={col,y-spread,col+1,y+spread+1};
        if (!FillRect(hdc,&arrow,ink)) return FALSE;
    }
    return TRUE;
}

static void paint(HWND hwnd)
{
    PAINTSTRUCT paint_info;
    const HDC dc=BeginPaint(hwnd,&paint_info);
    if (!dc) return;
    RECT client;
    HBRUSH gap=CreateSolidBrush(RGB(231,234,237));
    HBRUSH edge=CreateSolidBrush(RGB(105,116,124));
    HBRUSH face=CreateSolidBrush(RGB(247,249,251));
    HBRUSH ink=CreateSolidBrush(RGB(20,33,46));
    if (gap && edge && face && ink && GetClientRect(hwnd,&client) && FillRect(dc,&client,gap)) {
        draw_half(dc,half(client,FALSE),FALSE,edge,face,ink);
        draw_half(dc,half(client,TRUE),TRUE,edge,face,ink);
    }
    if (gap) DeleteObject(gap);
    if (edge) DeleteObject(edge);
    if (face) DeleteObject(face);
    if (ink) DeleteObject(ink);
    EndPaint(hwnd,&paint_info);
}

static void click(struct spin *s, LPARAM where)
{
    RECT client;
    if (!GetClientRect(s->hwnd,&client)) return;
    const INT x=(SHORT)LOWORD(where),y=(SHORT)HIWORD(where);
    const BOOL right=in(half(client,TRUE),x,y);
    if (!right && !in(half(client,FALSE),x,y)) return;
    const UINT_PTR id=GetWindowLongPtrW(s->hwnd,GWLP_ID);
    if (GetParent(s->hwnd)!=s->parent) return;
    NMUPDOWN note={{s->hwnd,id,UDN_DELTAPOS},s->pos,(right?1:-1)*(s->max<s->min?-1:1)};
    const LRESULT veto=SendMessageW(s->parent,WM_NOTIFY,id,(LPARAM)&note);
    /* The parent can synchronously change our range/value or destroy either
     * window. The WndProc lease retains memory but must not resurrect HWNDs. */
    if (!still_attached(s) || GetParent(s->hwnd)!=s->parent) return;
    if (!veto) s->pos=clamp(s,(LONGLONG)s->pos+note.iDelta);
    SendMessageW(s->parent,WM_HSCROLL,MAKEWPARAM(SB_THUMBPOSITION,(WORD)s->pos),(LPARAM)s->hwnd);
}

static LRESULT CALLBACK spin_proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (msg==WM_NCCREATE) {
        const CREATESTRUCTW *cs=(void *)l;
        return cs && cs->hwndParent && !cs->dwExStyle && supported_style(cs->style);
    }
    if (msg==WM_CREATE) {
        struct spin *s=HeapAlloc(GetProcessHeap(),0,sizeof(*s));
        if (!s) return -1;
        *s=(struct spin){.hwnd=hwnd,.parent=GetParent(hwnd),.tid=GetCurrentThreadId(),.refs=1,
            .min=100,.max=0};
        if (!s->parent) {HeapFree(GetProcessHeap(),0,s);return -1;}
        EnterCriticalSection(&lock);
        s->next=controls;
        controls=s;
        LeaveCriticalSection(&lock);
        return 0;
    }
    struct spin *s=hold(hwnd);
    if (!s) return DefWindowProcW(hwnd,msg,w,l);
    LRESULT ret=0;
    switch (msg) {
    case UDM_GETRANGE: ret=MAKELONG((WORD)s->max,(WORD)s->min);break;
    case UDM_SETRANGE: s->max=(SHORT)LOWORD(l);s->min=(SHORT)HIWORD(l);break;
    /* Pinned Wine sets the no-buddy read error in HIWORD, but still supplies
     * the bounded logical position in LOWORD. It is not a fabricated zero. */
    case UDM_GETPOS: ret=MAKELONG((WORD)clamp(s,s->pos),1);break;
    case UDM_SETPOS: ret=set_pos(s,(SHORT)LOWORD(l));break;
    case WM_PAINT: paint(hwnd);break;
    case WM_LBUTTONDOWN: click(s,l);break;
    case WM_NCDESTROY: detach(s);ret=DefWindowProcW(hwnd,msg,w,l);break;
    default: ret=DefWindowProcW(hwnd,msg,w,l);break;
    }
    release(s);
    return ret;
}

static ATOM class_atom(void)
{
    EnterCriticalSection(&lock);
    if (!spin_class) {
        const WNDCLASSW type={.lpfnWndProc=spin_proc,.lpszClassName=UPDOWN_CLASSW};
        spin_class=RegisterClassW(&type);
    }
    ATOM ret=spin_class;
    LeaveCriticalSection(&lock);
    return ret;
}

BOOL WINAPI execute_InitCommonControlsEx(const INITCOMMONCONTROLSEX *icc)
{
    if (!icc || icc->dwSize!=sizeof(*icc)) {SetLastError(ERROR_INVALID_PARAMETER);return FALSE;}
    if (icc->dwICC!=ICC_UPDOWN_CLASS) {SetLastError(ERROR_NOT_SUPPORTED);return FALSE;}
    return class_atom()!=0;
}

HWND WINAPI execute_CreateUpDownControl(DWORD style,INT x,INT y,INT cx,INT cy,
    HWND parent,INT id,HINSTANCE instance,HWND buddy,INT max,INT min,INT pos)
{
    if (!supported_style(style) || buddy) {SetLastError(ERROR_NOT_SUPPORTED);return NULL;}
    if (!parent || cx<=0 || cy<=0) {SetLastError(ERROR_INVALID_PARAMETER);return NULL;}
    const ATOM atom=class_atom();
    if (!atom) return NULL;
    HWND hwnd=CreateWindowExW(0,(LPCWSTR)(ULONG_PTR)atom,NULL,style,x,y,cx,cy,parent,
                             (HMENU)(INT_PTR)id,instance,NULL);
    if (!hwnd) return NULL;
    struct spin *s=hold(hwnd);
    if (!s) {DestroyWindow(hwnd);return NULL;}
    s->max=(SHORT)max;s->min=(SHORT)min;
    set_pos(s,(SHORT)pos);
    release(s);
    return hwnd;
}
