#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
int __cdecl _cputs(const char *);
static HWND primary;
static BOOL stage,continue_ltr;
static int close_x,close_y;
static const LRESULT sentinel=(LRESULT)0x7312cafe3eeddeadULL;

static LPARAM point(int x,int y) {return (LPARAM)(DWORD)((WORD)x|(DWORD)(WORD)y<<16);}

static int probe(HWND hwnd,UINT msg,int x,int y)
{
    LRESULT out=sentinel;
    BOOL consumed=DwmDefWindowProc(hwnd,msg,0,point(x,y),&out);
    if(!consumed) return out==sentinel?0:-2;
    return out==HTMAXBUTTON || out==HTCLOSE || out==HTMINBUTTON ? (int)out : -2;
}
static LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    switch(msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        if(BeginPaint(hwnd,&ps)) EndPaint(hwnd,&ps);
        return 0;
    }
    case WM_LBUTTONUP:
        if(hwnd==primary && !stage) continue_ltr=TRUE;
        return 0;
    case WM_CLOSE:
        if(hwnd==primary) {
            if(!stage || probe(hwnd,WM_NCHITTEST,close_x,close_y)!=HTCLOSE) {
                PostQuitMessage(36);
                return 0;
            }
            _cputs("physical-close-used-tested-caption");
            if(!DestroyWindow(hwnd)) PostQuitMessage(37);
            return 0;
        }
        break;
    case WM_DESTROY:
        if(hwnd==primary) PostQuitMessage(42);
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
struct samples { int l,r,y,c,m; };
static BOOL find(HWND hwnd,struct samples *out)
{
    RECT bounds,window;
    if(DwmGetWindowAttribute(hwnd,DWMWA_CAPTION_BUTTON_BOUNDS,&bounds,sizeof(bounds))!=S_OK ||
       !GetWindowRect(hwnd,&window) || bounds.right<=bounds.left || bounds.bottom<=bounds.top ||
       bounds.right-bounds.left>150) return FALSE;
    *out=(struct samples){window.left+bounds.left,window.left+bounds.right,
        window.top+(bounds.top+bounds.bottom)/2,-1,-1};
    for(int x=out->l+3;x<out->r;x+=5) {
        int hit=probe(hwnd,WM_NCHITTEST,x,out->y);
        if(hit==HTCLOSE && out->c<0) out->c=x;
        else if(hit==HTMAXBUTTON && out->m<0) out->m=x;
        else if(hit<0) return FALSE;
    }
    return TRUE;
}
static char *append(char *d,unsigned n)
{
    char reverse[12];
    unsigned count=0;
    do {reverse[count++]=(char)('0'+n%10); n/=10;} while(n);
    while(count) *d++=reverse[--count];
    return d;
}
static void report(const struct samples *e,char direction)
{
    char text[45]={'h','i','t','-',direction,':'};
    char *p=append(text+6,e->m); *p++=',';
    p=append(p,e->c); *p++=',';
    p=append(p,e->y); *p=0;
    _cputs(text);
}
int start(void)
{
    WNDCLASSW wc={.lpfnWndProc=proc,.lpszClassName=L"DWM Caption Hit Guest"};
    if(!RegisterClassW(&wc)) return 20;
    const DWORD style=WS_OVERLAPPEDWINDOW|WS_VISIBLE;
    primary=CreateWindowExW(0,wc.lpszClassName,L"Real caption",style,20,24,330,145,NULL,NULL,NULL,NULL);
#ifdef EXECUTE_DWM_FIXTURE_MATRIX
    HWND other_owner=primary;
#else
    HWND other_owner=NULL;
#endif
    HWND other=CreateWindowExW(0,wc.lpszClassName,L"Other caption",style,410,28,245,130,other_owner,NULL,NULL,NULL);
    HWND drift=CreateWindowExW(0,wc.lpszClassName,L"Diverged caption",style,410,210,245,130,NULL,NULL,NULL,NULL);
    HWND hidden=CreateWindowExW(0,wc.lpszClassName,L"Hidden caption",style&~WS_VISIBLE,410,28,245,130,NULL,NULL,NULL,NULL);
    if(!primary || !other || !drift || !hidden) return 21;
    struct samples regular;
    if(!find(primary,&regular)) return 22;
    if(regular.c<0 && regular.m<0) {
        if(probe(primary,WM_NCMOUSELEAVE,regular.l,regular.y) ||
           !DestroyWindow(other) || !DestroyWindow(drift) || !DestroyWindow(hidden)) return 23;
        DestroyWindow(primary);
        return 25;
    }
    if(regular.c<0 || regular.m<0 || regular.c<=regular.m) return 24;
    if(probe(other,WM_NCHITTEST,regular.c,regular.y) ||
       probe(NULL,WM_NCHITTEST,regular.c,regular.y) ||
       probe((HWND)(ULONG_PTR)0x4321,WM_NCHITTEST,regular.c,regular.y) ||
       probe((HWND)((ULONG_PTR)primary|0x123400000000ULL),WM_NCHITTEST,regular.c,regular.y) ||
       probe(primary,WM_NCHITTEST,-1,-1) ||
       probe(primary,WM_NCHITTEST,regular.c,regular.y+90) ||
       probe(primary,WM_NCMOUSELEAVE,regular.c,regular.y) ||
       DwmDefWindowProc(primary,WM_NCHITTEST,0,point(regular.c,regular.y),NULL)) return 26;

    struct samples wrong,second;
    if(!find(other,&second) || second.c<0 || second.m<0) return 44;
    if(!find(drift,&wrong)) return 43;
    if(wrong.m>=0 || wrong.c>=0) { report(&wrong,'D'); return 27; }
    if(!find(hidden,&wrong) || wrong.m>=0 || wrong.c>=0) return 28;
    BOOL enabled=TRUE;
    if(DwmSetWindowAttribute(primary,DWMWA_CLOAK,&enabled,sizeof(enabled))!=S_OK ||
       probe(primary,WM_NCHITTEST,regular.c,regular.y)) return 29;
#ifdef EXECUTE_DWM_FIXTURE_MATRIX
    /* Cross-check both API slices on the same loaded DLL and owned HWND.
     * A real formerly-positive caption must disappear under inherited cloak. */
    DWORD observed=0;
    if(DwmGetWindowAttribute(other,DWMWA_CLOAKED,&observed,sizeof(observed))!=S_OK ||
       (observed!=DWM_CLOAKED_APP && observed!=DWM_CLOAKED_INHERITED) ||
       probe(other,WM_NCHITTEST,second.c,second.y)) return 45;
    _cputs(observed==DWM_CLOAKED_INHERITED?"matrix-owner-reason-4":"matrix-owner-reason-1");
#endif
    enabled=FALSE;
    if(DwmSetWindowAttribute(primary,DWMWA_CLOAK,&enabled,sizeof(enabled))!=S_OK ||
       probe(primary,WM_NCHITTEST,regular.c,regular.y)!=HTCLOSE) return 30;
#ifdef EXECUTE_DWM_FIXTURE_MATRIX
    if(DwmGetWindowAttribute(other,DWMWA_CLOAKED,&observed,sizeof(observed))!=S_OK ||
       observed || probe(other,WM_NCHITTEST,second.c,second.y)!=HTCLOSE) return 46;
    _cputs("matrix-uncloak-restores-owned-caption");
#endif
    if(!DestroyWindow(other) || !DestroyWindow(drift) || !DestroyWindow(hidden) ||
       probe(other,WM_NCHITTEST,second.c,second.y)) return 31;
    report(&regular,'L');
    _cputs("dwm-caption-awaiting-rtl");
    MSG msg;
    int got;
    while(!continue_ltr && (got=GetMessageW(&msg,NULL,0,0))>0) DispatchMessageW(&msg);
    if(!continue_ltr) return 39;

    BOOL rtl=TRUE;
    struct samples mirrored;
    if(DwmSetWindowAttribute(primary,DWMWA_NONCLIENT_RTL_LAYOUT,&rtl,sizeof(rtl))!=S_OK ||
       !find(primary,&mirrored) || mirrored.c<0 || mirrored.m<0 ||
       mirrored.c>=mirrored.m || mirrored.r>=regular.l ||
       probe(primary,WM_NCHITTEST,regular.c,regular.y)) return 32;
    report(&mirrored,'R');
    close_x=mirrored.c; close_y=mirrored.y;
    stage=TRUE;
    _cputs("dwm-caption-ready-physical-close");
    while((got=GetMessageW(&msg,NULL,0,0))>0) DispatchMessageW(&msg);
    return got<0?38:(int)msg.wParam;
}
