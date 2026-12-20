/* An explicit local USER32 fixture using only the selected unmodified full
 * Wine GDI plane. A paint HDC is a selected memory DIB (OBJ_MEMDC), not
 * an emulated DISPLAY device, a host handle, or a compact GDI handle. */
#include <intrin.h>
#define WINE_GDI_WINDOW_LIMIT 8
struct wine_gdi_window {
    HWND hwnd;
    HDC dc;
    HBITMAP bitmap;
    HMENU menu;
    int width,height;
    DWORD *bgr,*rgba;
};
static struct wine_gdi_window wine_gdi_windows[WINE_GDI_WINDOW_LIMIT];
static volatile LONG wine_gdi_window_tid;

static BOOL wine_gdi_window_is_owner(HWND hwnd)
{
    DWORD pid=0;
    const DWORD tid=GetWindowThreadProcessId(hwnd,&pid);
    return tid && tid==GetCurrentThreadId() && pid==GetCurrentProcessId();
}
static BOOL wine_gdi_window_has_table(void)
{
    return (DWORD)_InterlockedCompareExchange(&wine_gdi_window_tid,0,0)==GetCurrentThreadId();
}
static struct wine_gdi_window *wine_gdi_window_by_dc(HDC dc)
{
    if (!dc || !wine_gdi_window_has_table()) return NULL;
    for (unsigned i=0;i<WINE_GDI_WINDOW_LIMIT;++i)
        if (wine_gdi_windows[i].dc==dc && wine_gdi_window_is_owner(wine_gdi_windows[i].hwnd))
            return wine_gdi_windows+i;
    return NULL;
}
static BOOL wine_gdi_window_sizes(int w,int h)
{
    return w>0 && w<=4096 && h>0 && h<=4096;
}

static HBITMAP wine_gdi_window_alloc(HDC dc,int w,int h,DWORD **bgr,DWORD **rgba)
{
    const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=w,
        .biHeight=-h,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    const size_t count=(size_t)w*h;
    void *px=NULL;
    HBITMAP bmp=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&px,NULL,0);
    if (!bmp || !px) {
        if (bmp) DeleteObject(bmp);
        return NULL;
    }
    *rgba=HeapAlloc(GetProcessHeap(),0,count*4);
    if (!*rgba) {
        DeleteObject(bmp);
        return NULL;
    }
    *bgr=px;
    for (size_t i=0;i<count;++i) (*bgr)[i]=0xff000000;
    return bmp;
}

static HDC DisplayDC(HWND hwnd,int w,int h,HMENU menu)
{
    if (!wine_gdi_window_sizes(w,h) || !wine_gdi_window_is_owner(hwnd)) return NULL;
    /* The full Wine provider itself authenticates the initial owning TID
     * before minting its handle, so no foreign thread can claim the table. */
    HDC dc=CreateCompatibleDC(NULL);
    if (!dc) return NULL;
    const LONG tid=GetCurrentThreadId(),old=_InterlockedCompareExchange(&wine_gdi_window_tid,tid,0);
    if (old && old!=tid) { DeleteDC(dc); return NULL; }
    struct wine_gdi_window *entry=NULL;
    for (unsigned i=0;i<WINE_GDI_WINDOW_LIMIT;++i) {
        if (wine_gdi_windows[i].hwnd==hwnd) { DeleteDC(dc); return NULL; }
        if (!entry && !wine_gdi_windows[i].hwnd) entry=wine_gdi_windows+i;
    }
    if (!entry) { DeleteDC(dc); return NULL; }
    struct wine_gdi_window fresh={.hwnd=hwnd,.dc=dc,.menu=menu,.width=w,.height=h};
    fresh.bitmap=wine_gdi_window_alloc(dc,w,h,&fresh.bgr,&fresh.rgba);
    if (!fresh.bitmap || !SelectObject(dc,fresh.bitmap)) {
        if (fresh.bitmap) DeleteObject(fresh.bitmap);
        if (fresh.rgba) HeapFree(GetProcessHeap(),0,fresh.rgba);
        DeleteDC(dc);
        return NULL;
    }
    *entry=fresh;
    return dc;
}
static HDC DisplayWindowDC(HWND hwnd)
{
    if (!wine_gdi_window_has_table() || !wine_gdi_window_is_owner(hwnd)) return NULL;
    for (unsigned i=0;i<WINE_GDI_WINDOW_LIMIT;++i)
        if (wine_gdi_windows[i].hwnd==hwnd) return wine_gdi_windows[i].dc;
    return NULL;
}
static BOOL wine_gdi_window_matches(struct wine_gdi_window *w)
{
    DIBSECTION dib;
    return w && GetCurrentObject(w->dc,OBJ_BITMAP)==w->bitmap &&
        GetObjectW(w->bitmap,sizeof(dib),&dib)==sizeof(dib) &&
        dib.dsBm.bmBits==w->bgr && dib.dsBm.bmWidth==w->width &&
        dib.dsBm.bmHeight==w->height && dib.dsBm.bmWidthBytes==w->width*4 &&
        dib.dsBm.bmPlanes==1 && dib.dsBm.bmBitsPixel==32 &&
        /* Pinned Wine DIB_GetObject reports absolute heights, including
         * dsBmih. Top-down is our original creation contract, established
         * by matching this exact owned handle and backing address. */
        dib.dsBmih.biHeight==w->height && dib.dsBmih.biCompression==BI_RGB && !dib.dshSection;
}
static BOOL wine_gdi_window_paintable(HDC dc)
{
    return wine_gdi_window_matches(wine_gdi_window_by_dc(dc));
}
static BOOL DisplayResizeDC(HDC dc,int width,int height)
{
    struct wine_gdi_window *w=wine_gdi_window_by_dc(dc);
    if (!wine_gdi_window_sizes(width,height) || !wine_gdi_window_matches(w)) return FALSE;
    if (width==w->width && height==w->height) return TRUE;
    DWORD *bgr,*rgba;
    HBITMAP next=wine_gdi_window_alloc(dc,width,height,&bgr,&rgba);
    if (!next) return FALSE;
    if (SelectObject(dc,next)!=w->bitmap) {
        DeleteObject(next);
        HeapFree(GetProcessHeap(),0,rgba);
        return FALSE;
    }
    const HBITMAP old=w->bitmap;
    DWORD *scratch=w->rgba;
    w->bitmap=next; w->bgr=bgr; w->rgba=rgba; w->width=width; w->height=height;
    DeleteObject(old);
    HeapFree(GetProcessHeap(),0,scratch);
    return TRUE;
}
static HMENU DisplayFreeDC(HDC dc)
{
    struct wine_gdi_window *w=wine_gdi_window_by_dc(dc);
    if (!w) return NULL;
    const struct wine_gdi_window old=*w;
    *w=(struct wine_gdi_window){0};
    DeleteDC(old.dc);
    DeleteObject(old.bitmap); /* Only the DIB we made, even after replacement. */
    HeapFree(GetProcessHeap(),0,old.rgba);
    return old.menu;
}
static HMENU DisplayMenu(HDC dc)
{
    const struct wine_gdi_window *w=wine_gdi_window_by_dc(dc);
    return w ? w->menu : NULL;
}
static BOOL DisplaySetMenu(HDC dc,HMENU menu)
{
    struct wine_gdi_window *w=wine_gdi_window_by_dc(dc);
    if (!w) return FALSE;
    w->menu=menu;
    return TRUE;
}
static void *wine_gdi_window_rgba(HDC dc,const RECT *box)
{
    struct wine_gdi_window *w=wine_gdi_window_by_dc(dc);
    if (!wine_gdi_window_matches(w) || box->left || box->top ||
        box->right!=w->width || box->bottom!=w->height) return NULL;
    const size_t count=(size_t)w->width*w->height;
    for (size_t i=0;i<count;++i) {
        const DWORD px=w->bgr[i];
        w->rgba[i]=0xff000000u|((px>>16)&255)|(px&0xff00u)|((px&255)<<16);
    }
    return w->rgba;
}
