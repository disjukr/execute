#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <commoncontrols.h>

BOOL WINAPI Shell_GetImageLists(HIMAGELIST *,HIMAGELIST *);
BOOL WINAPI ExecuteTestRetireShellImageLists(void);
HRESULT WINAPI ExecuteTestAppendPeImageListIcon(PCWSTR,INT,INT *);
extern int __cdecl _cputs(const char *);

static HIMAGELIST small,large;
static const IID iid_list={0x46eb5926,0x582e,0x4017,{0x9f,0xdf,0xe8,0x99,0x8d,0xaa,0x09,0x50}};
static const WCHAR good[]=L"C:\\Icons\\registered.dll",bad[]=L"C:\\Icons\\bad-large.dll";
static const WCHAR missing[]=L"C:\\Icons\\missing.dll",denied[]=L"C:\\Icons\\denied.dll";
static const WCHAR foreign[]=L"\\\\Device\\share\\foreign.dll";

static BOOL paint(HWND hwnd,INT index,BOOL appended,const char *marker)
{
    if (!InvalidateRect(hwnd,NULL,FALSE)) return FALSE;
    PAINTSTRUCT paint;
    HDC dc=BeginPaint(hwnd,&paint);
    if (!dc) return FALSE;
    RECT area={0,0,124,54};
    HBRUSH white=CreateSolidBrush(RGB(255,255,255));
    BOOL ok=white && FillRect(dc,&area,white) &&
        ImageList_Draw(small,0,dc,4,20,ILD_NORMAL) && ImageList_Draw(large,1,dc,28,4,ILD_NORMAL);
    if (white) DeleteObject(white);
    const BOOL s=ImageList_Draw(small,index,dc,64,20,ILD_NORMAL),l=ImageList_Draw(large,index,dc,84,4,ILD_NORMAL);
    if (!EndPaint(hwnd,&paint) || !ok || s!=appended || l!=appended) return FALSE;
    _cputs(marker);
    return TRUE;
}

#ifdef TEST_VISUAL_STATES
#include "extractor.h"
HRESULT WINAPI ExecuteTestCreateShellVisualStates(PCWSTR,INT,PCWSTR,INT,IExtractIconW **);
static const WCHAR opened[]=L"C:\\Icons\\opened.dll";
static const IID iid_icon={0x000214fa,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID iid_unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static BOOL same_path(PCWSTR a,PCWSTR b)
{
    while (*a && *a==*b) { a++; b++; }
    return *a==*b;
}
static BOOL paint_state(HWND hwnd,IExtractIconW *icon,UINT flags,PCWSTR expected,INT n,const char *marker)
{
    WCHAR path[MAX_PATH];
    INT selector=99,index=-1;
    UINT policy=0;
    if (icon_methods(icon)->GetIconLocation(icon,flags,path,MAX_PATH,&selector,&policy)!=S_OK ||
        !same_path(path,expected) || selector || policy!=GIL_DONTCACHE) return FALSE;
    /* Physical path/index: caller uses the real checked two-size decoder
     * without a default path-keyed cache or a fabricated icon handle. */
    return ExecuteTestAppendPeImageListIcon(path,selector,&index)==S_OK && index==n &&
        paint(hwnd,n,TRUE,marker);
}
#endif

#ifdef TEST_ASYNC_VISUAL
typedef void (WINAPI *icon_done)(IUnknown *,void *,INT,INT);
HRESULT WINAPI ExecuteTestQueueIconCompletion(HWND,INT,INT,icon_done,IUnknown *,void *,UINT_PTR *);
HRESULT WINAPI ExecuteTestPumpIconCompletion(UINT_PTR,BOOL,DWORD *);
struct callback_receipt {
    volatile LONG released, called;
    DWORD tid;
    INT normal,open;
    void *tag;
};
struct callback_context {
    IUnknown iface;
    volatile LONG refs;
    struct callback_receipt *receipt;
};
static ULONG WINAPI context_ref(IUnknown *ctx)
{ return InterlockedIncrement(&((struct callback_context *)ctx)->refs); }
static ULONG WINAPI context_free(IUnknown *ctx)
{
    struct callback_context *owned=(struct callback_context *)ctx;
    LONG refs=InterlockedDecrement(&owned->refs);
    if (!refs) {
        struct callback_receipt *receipt=owned->receipt;
        HeapFree(GetProcessHeap(),0,owned);
        InterlockedIncrement(&receipt->released);
    }
    return refs;
}
static HRESULT WINAPI context_qi(IUnknown *ctx,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    for (UINT i=0;i<sizeof(IID);i++)
        if (((const BYTE *)iid)[i]!=((const BYTE *)&iid_unknown)[i]) return E_NOINTERFACE;
    *out=ctx;
    context_ref(ctx);
    return S_OK;
}
static IUnknownVtbl context_vtable={context_qi,context_ref,context_free};
static struct callback_context *new_context(struct callback_receipt *receipt)
{
    struct callback_context *value=HeapAlloc(GetProcessHeap(),0,sizeof(*value));
    if (!value) return NULL;
    value->iface.lpVtbl=&context_vtable;
    value->refs=1;
    value->receipt=receipt;
    return value;
}
static void WINAPI on_icon_pair(IUnknown *ctx,void *tag,INT normal,INT open)
{
    struct callback_context *owned=(struct callback_context *)ctx;
    struct callback_receipt *receipt=owned->receipt;
    if (owned->refs!=1 || receipt->released) return;
    receipt->tid=GetCurrentThreadId();
    receipt->tag=tag;
    receipt->normal=normal;
    receipt->open=open;
    InterlockedIncrement(&receipt->called);
}
static BOOL exercise_async(HWND hwnd,LPCWSTR window_class)
{
    struct callback_receipt delivered={0},canceled={0},destroyed={0};
    struct callback_context *live=new_context(&delivered);
    struct callback_context *cancel=new_context(&canceled);
    struct callback_context *dead_context=new_context(&destroyed);
    if (!live || !cancel || !dead_context) return FALSE;
    const UINT_PTR key=0x8877665544332211ull;
    UINT_PTR a=99,b=99,c=99,denied=99;
    DWORD outcome=99;
    if (ExecuteTestQueueIconCompletion(hwnd,0,2,on_icon_pair,&live->iface,NULL,&denied)!=E_INVALIDARG ||
        denied || ExecuteTestQueueIconCompletion(hwnd,3,222,on_icon_pair,&live->iface,NULL,&denied)!=E_INVALIDARG ||
        denied || live->refs!=1) return FALSE;
    if (ExecuteTestQueueIconCompletion(hwnd,3,2,on_icon_pair,&live->iface,(void *)key,&a)!=E_PENDING ||
        !a || delivered.called || live->refs!=2 || ExecuteTestRetireShellImageLists() ||
        context_free(&live->iface)!=1 ||
        ExecuteTestPumpIconCompletion(a,FALSE,&outcome)!=S_OK || outcome!=42 ||
        delivered.called!=1 || delivered.released!=1 || delivered.tid==GetCurrentThreadId() ||
        delivered.normal!=3 || delivered.open!=2 || delivered.tag!=(void *)key ||
        ExecuteTestPumpIconCompletion(a,FALSE,&outcome)!=HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
        return FALSE;
    if (!paint(hwnd,delivered.open,TRUE,"async-open") ||
        !paint(hwnd,delivered.normal,TRUE,"async-closed")) return FALSE;
    if (ExecuteTestQueueIconCompletion(hwnd,3,2,on_icon_pair,&cancel->iface,NULL,&b)!=E_PENDING ||
        !b || a==b || context_free(&cancel->iface)!=1 ||
        ExecuteTestPumpIconCompletion(b,TRUE,&outcome)!=S_OK || outcome!=43 ||
        canceled.called || canceled.released!=1)
        return FALSE;
    HWND dead=CreateWindowExW(0,window_class,L"Disposable async owner",WS_POPUP,
        30,30,30,30,NULL,NULL,NULL,NULL);
    if (!dead || ExecuteTestQueueIconCompletion(dead,3,2,on_icon_pair,&dead_context->iface,NULL,&c)!=E_PENDING ||
        !c || c==b || context_free(&dead_context->iface)!=1 || !DestroyWindow(dead) ||
        ExecuteTestPumpIconCompletion(c,FALSE,&outcome)!=S_OK || outcome!=43 ||
        destroyed.called || destroyed.released!=1)
        return FALSE;
    struct callback_context *late=new_context(&destroyed);
    return late &&
        ExecuteTestQueueIconCompletion(dead,3,2,on_icon_pair,&late->iface,NULL,&denied)==E_ACCESSDENIED &&
        !denied && late->refs==1 && context_free(&late->iface)==0 && destroyed.released==2;
}
#endif

int start(void)
{
    INT index=99;
    if (ExecuteTestAppendPeImageListIcon(good,0,&index)!=E_ACCESSDENIED || index!=-1 ||
        ExecuteTestAppendPeImageListIcon(good,0,NULL)!=E_POINTER) return 10;
    const HMODULE shell=GetModuleHandleW(L"shell32.dll");
    if (!shell || GetProcAddress(shell,MAKEINTRESOURCEA(77)) || GetProcAddress(shell,MAKEINTRESOURCEA(787))) return 11;
    if (!Shell_GetImageLists(&large,&small) || !large || !small || large==small ||
        ImageList_GetImageCount(large)!=2 || ImageList_GetImageCount(small)!=2 ||
        ImageList_Destroy(large) || ImageList_Destroy(small)) return 12;
    IImageList *held=NULL;
    if (HIMAGELIST_QueryInterface(small,&iid_list,(void **)&held)!=S_OK ||
        (HIMAGELIST)held!=small) return 13;

    if (GetModuleHandleW(L"comctl32.dll") &&
        !GetProcAddress(GetModuleHandleW(L"comctl32.dll"),"ExecuteBeginOwnedImageListAppend")) {
        if (ExecuteTestAppendPeImageListIcon(good,0,&index)!=E_NOTIMPL || index!=-1 ||
            ImageList_GetImageCount(small)!=2 || ImageList_GetImageCount(large)!=2 ||
            !ExecuteTestRetireShellImageLists() || IImageList_Release(held))
            return 14;
        return 43;
    }

    WNDCLASSW wc={.lpfnWndProc=DefWindowProcW,.lpszClassName=L"Execute PE Icon Pair Fixture"};
    if (!RegisterClassW(&wc)) return 15;
    HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"Decoded paired PE icons",WS_POPUP|WS_VISIBLE,
        10,10,124,54,NULL,NULL,NULL,NULL);
    if (!hwnd || !paint(hwnd,2,FALSE,"pe-before")) return 16;
    if (ExecuteTestAppendPeImageListIcon(foreign,0,&index)!=E_INVALIDARG || index!=-1 ||
        ExecuteTestAppendPeImageListIcon(good,-1,&index)!=E_INVALIDARG || index!=-1 ||
        ExecuteTestAppendPeImageListIcon(missing,0,&index)!=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || index!=-1 ||
        ExecuteTestAppendPeImageListIcon(denied,0,&index)!=E_ACCESSDENIED || index!=-1 ||
        ExecuteTestAppendPeImageListIcon(bad,0,&index)!=HRESULT_FROM_WIN32(ERROR_BAD_FORMAT) || index!=-1 ||
        ImageList_GetImageCount(small)!=2 || ImageList_GetImageCount(large)!=2 ||
        !paint(hwnd,2,FALSE,"pe-rejected")) return 17;

#ifdef TEST_VISUAL_STATES
    IExtractIconW *icon=(void *)1,*again=NULL;
    if (ExecuteTestCreateShellVisualStates(good,0,bad,0,&icon)!=HRESULT_FROM_WIN32(ERROR_BAD_FORMAT) ||
        icon || ImageList_GetImageCount(small)!=2 || ImageList_GetImageCount(large)!=2 ||
        !paint(hwnd,2,FALSE,"state-rejected")) return 24;
    if (ExecuteTestCreateShellVisualStates(good,0,opened,0,&icon)!=S_OK || !icon ||
        icon_methods(icon)->QueryInterface(icon,&iid_unknown,(void **)&again)!=S_OK ||
        again!=icon || icon_methods(again)->Release(again)!=1 ||
        icon_methods(icon)->QueryInterface(icon,&iid_icon,(void **)&again)!=S_OK ||
        again!=icon || icon_methods(icon)->Release(icon)!=1) return 25;
    WCHAR path[2]={L'!',0};
    INT selector=99;
    UINT policy=99;
    if (icon_methods(again)->GetIconLocation(again,GIL_ASYNC,path,2,&selector,&policy)!=E_NOTIMPL ||
        *path || selector || policy) return 26;
    if (!paint_state(hwnd,again,GIL_FORSHELL|GIL_OPENICON,opened,2,"state-open") ||
        !paint_state(hwnd,again,GIL_FORSHELL,good,3,"state-closed") ||
        icon_methods(again)->Release(again)!=0) return 27;
#ifdef TEST_ASYNC_VISUAL
    if (!exercise_async(hwnd,wc.lpszClassName)) return 28;
#endif
    const INT count=4;
#else
    if (ExecuteTestAppendPeImageListIcon(good,0,&index)!=S_OK || index!=2) return 18;
    if (!paint(hwnd,2,TRUE,"pe-committed")) return 22;
    const INT count=3;
#endif
    HIMAGELIST same_large=NULL,same_small=NULL;
    if (!Shell_GetImageLists(&same_large,&same_small) || same_large!=large || same_small!=small ||
        ImageList_GetImageCount(small)!=count || ImageList_GetImageCount(large)!=count ||
        ImageList_Destroy(small) || ImageList_Destroy(large))
        return 19;
    if (!ExecuteTestRetireShellImageLists() ||
        ExecuteTestAppendPeImageListIcon(good,0,&index)!=E_ACCESSDENIED || index!=-1 ||
        ImageList_GetImageCount(large) || ImageList_GetImageCount(small)!=count || IImageList_Release(held) ||
        ImageList_GetImageCount(small) || !DestroyWindow(hwnd)) return 20;
    return 42;
}
