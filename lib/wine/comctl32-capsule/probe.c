#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include "../comctl32-arrays/arrays.h"

BOOL WINAPI execute_Str_SetPtrW(WCHAR **,const WCHAR *);
BOOL WINAPI Shell_GetImageLists(HIMAGELIST *,HIMAGELIST *);
BOOL WINAPI ExecuteTestRetireShellImageLists(void);
static const IID iid_list={0x46eb5926,0x582e,0x4017,{0x9f,0xdf,0xe8,0x99,0x8d,0xaa,0x09,0x50}};
static const WCHAR type[]=L"COMCTL Capsule Cohabitation";
#define CHECK(test,code) do { if (!(test)) ExitProcess(code); } while (0)

static unsigned follows,added,released;
#ifdef COMCTL_COMPACT_ALPHA
__declspec(dllimport) INT _cputs(const char *);
static HIMAGELIST paint_small,paint_large;
static void paint_pair(HWND hwnd,HIMAGELIST small,HIMAGELIST large,COLORREF background,const char *marker)
{
    PAINTSTRUCT info;
    CHECK(InvalidateRect(hwnd,NULL,FALSE),60);
    HDC dc=BeginPaint(hwnd,&info);
    HBRUSH brush=CreateSolidBrush(background);
    CHECK(dc && brush && info.rcPaint.right==75 && info.rcPaint.bottom==50 &&
          FillRect(dc,&info.rcPaint,brush) && DeleteObject(brush),61);
    /* Both original destination rectangles must fit the admitted window
     * surface. An actual disjoint application clip leaves only the two
     * reference pixels; out-of-device calls stay unsupported. */
    HRGN clip=CreateRectRgn(13,2,14,3), other=CreateRectRgn(47,20,48,21);
    CHECK(clip && other && CombineRgn(clip,clip,other,RGN_OR)==COMPLEXREGION &&
          SelectClipRgn(dc,clip)==COMPLEXREGION,65);
    CHECK(ImageList_Draw(small,0,dc,0,2,ILD_NORMAL) &&
          ImageList_Draw(large,1,dc,43,18,ILD_NORMAL),62);
    CHECK(!ImageList_Draw(small,0,dc,50,10,ILD_TRANSPARENT) &&
          !ImageList_Draw(large,2,dc,0,16,ILD_NORMAL) &&
          !ImageList_Draw(large,0,dc,75,40,ILD_NORMAL) &&
           ImageList_Draw(large,0,dc,0,16,ILD_NORMAL),63);
    CHECK(SelectClipRgn(dc,NULL) && DeleteObject(clip) && DeleteObject(other) &&
          EndPaint(hwnd,&info),64);
    _cputs(marker);
}
#endif
#ifdef COMCTL_NOTIFY
extern LRESULT WINAPI execute_SendNotify(HWND,HWND,UINT,NMHDR *);
struct notice { NMHDR header; UINT64 value; };
static struct notice payload;
static HWND sender;
static const UINT code=0x416259a3u;
static const UINT64 value=0x1234567890ull;
static const LRESULT receipt=(LRESULT)0x7630421039d4be0aull;
static unsigned caught,delivered;
#endif
static LRESULT CALLBACK original(HWND hwnd,UINT m,WPARAM w,LPARAM l)
{
    if (m==WM_APP) {++follows;return 23;}
#ifdef COMCTL_COMPACT_ALPHA
    if (m==WM_APP+1 && w<=1 && !l) {
        const COLORREF background=w ? RGB(255,255,255) : RGB(0,0,0);
        paint_pair(hwnd,paint_small,paint_large,background,w?"frame-compact-white":"frame-compact-black");
        return 39;
    }
#endif
#ifdef COMCTL_NOTIFY
    if (m==WM_NOTIFY) {
        CHECK(++delivered==1 && caught==1 && l==(LPARAM)&payload && !w &&
              payload.header.hwndFrom==sender && !payload.header.idFrom &&
              payload.header.code==code && payload.value==value+1,24);
        payload.value+=2;
        return receipt;
    }
#endif
    return DefWindowProcW(hwnd,m,w,l);
}
static LRESULT CALLBACK subclass(HWND hwnd,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data)
{
    CHECK(id==3 && data==(DWORD_PTR)0xfacedead12345678ull,20);
    if (m==WM_APP) return DefSubclassProc(hwnd,m,w,l)+7;
#ifdef COMCTL_COMPACT_ALPHA
    if (m==WM_APP+1) return DefSubclassProc(hwnd,m,w,l)+7;
#endif
#ifdef COMCTL_NOTIFY
    if (m==WM_NOTIFY) {
        CHECK(++caught==1 && l==(LPARAM)&payload && payload.value==value,25);
        ++payload.value;
        return DefSubclassProc(hwnd,m,w,l)+7;
    }
#endif
    return DefSubclassProc(hwnd,m,w,l);
}
static UINT CALLBACK page_callback(HWND hwnd,UINT message,PROPSHEETPAGEW *page)
{
    CHECK(!hwnd && page && page->pszTitle && page->pszTitle[0]==L'A',21);
    if (message==PSPCB_ADDREF) ++added;
    if (message==PSPCB_RELEASE) ++released;
    return 1;
}
void start(void)
{
    INITCOMMONCONTROLSEX init={0,ICC_WIN95_CLASSES};
    CHECK(!InitCommonControlsEx(NULL) && !InitCommonControlsEx(&init),201);
    init.dwSize=sizeof(init);
    CHECK(InitCommonControlsEx(&init),202);
    const HMODULE ctl=GetModuleHandleW(L"comctl32.dll"),shell=GetModuleHandleW(L"shell32.dll");
    CHECK(ctl && shell,30);
    void (WINAPI *legacy_init)(void)=(void *)GetProcAddress(ctl,(const char *)17);
    CHECK(legacy_init && (FARPROC)legacy_init==GetProcAddress(ctl,"InitCommonControls"),203);
    legacy_init();
    CHECK(GetProcAddress(shell,(const char *)71) &&
          GetProcAddress(shell,(const char *)71)==GetProcAddress(shell,"Shell_GetImageLists"),31);
    CHECK(GetProcAddress(ctl,(const char *)410) && GetProcAddress(ctl,(const char *)412) &&
          GetProcAddress(ctl,(const char *)413) &&
          GetProcAddress(ctl,(const char *)410)==GetProcAddress(ctl,"SetWindowSubclass") &&
          GetProcAddress(ctl,(const char *)412)==GetProcAddress(ctl,"RemoveWindowSubclass") &&
          GetProcAddress(ctl,(const char *)413)==GetProcAddress(ctl,"DefSubclassProc"),32);
    CHECK(GetProcAddress(ctl,(const char *)236) && GetProcAddress(ctl,(const char *)328) &&
          GetProcAddress(ctl,"CreatePropertySheetPageW") &&
          !GetProcAddress(ctl,(const char *)16),33);
#ifdef COMCTL_NOTIFY
    CHECK(GetProcAddress(ctl,(const char *)341) && !GetProcAddress(ctl,"execute_SendNotify"),34);
#else
    CHECK(!GetProcAddress(ctl,(const char *)341),34);
#endif
    HIMAGELIST large=NULL,small=NULL;
    CHECK(Shell_GetImageLists(&large,&small) && large && small && large!=small,2);
    INT cx=0,cy=0;
    CHECK(ImageList_GetIconSize(large,&cx,&cy) && cx==32 && cy==32 &&
          ImageList_GetIconSize(small,&cx,&cy) && cx==16 && cy==16 &&
          ImageList_GetImageCount(large)==2 && ImageList_GetImageCount(small)==2 &&
          !ImageList_Destroy(large) && !ImageList_Destroy(small),3);
    IImageList *held=NULL;
    CHECK(HIMAGELIST_QueryInterface(small,&iid_list,(void **)&held)==S_OK && (HIMAGELIST)held==small,4);

    DWORD needle=0x1234,record=0;
    ArrayPtr arr=execute_DPA_Create(0);
    CHECK(arr && execute_DPA_InsertPtr(arr,0,&needle)==0 && execute_DPA_GetPtr(arr,0)==&needle &&
          execute_DPA_Destroy(arr),5);
    ArrayBytes rec=execute_DSA_Create(sizeof(record),1);
    CHECK(rec && execute_DSA_InsertItem(rec,0,&needle)==0 &&
          execute_DSA_GetItem(rec,0,&record) && record==needle,6);
    execute_DSA_DestroyCallback(rec,NULL,NULL);

    WCHAR *str=NULL,caller[]=L"ABC";
    CHECK(execute_Str_SetPtrW(&str,caller) && str!=caller && str[0]==L'A' && str[2]==L'C',7);
    CHECK(execute_Str_SetPtrW(&str,str+1) && str[0]==L'B' && str[1]==L'C' &&
          execute_Str_SetPtrW(&str,NULL) && !str,8);
    PROPSHEETPAGEW descriptor={.dwSize=sizeof(descriptor),.dwFlags=PSP_USETITLE|PSP_USECALLBACK,
        .pszTemplate=MAKEINTRESOURCEW(17),.pszTitle=caller,.pfnCallback=page_callback};
    const HPROPSHEETPAGE page=CreatePropertySheetPageW(&descriptor);
    caller[0]=L'X';
    CHECK(page && added==1 && !released && DestroyPropertySheetPage(page) &&
          released==1 && !DestroyPropertySheetPage(page),9);

    const WNDCLASSW klass={.lpfnWndProc=original,.lpszClassName=type};
    CHECK(RegisterClassW(&klass),10);
    HWND hwnd=CreateWindowExW(0,type,type,WS_POPUP|WS_VISIBLE,8,13,75,50,NULL,NULL,NULL,NULL);
    CHECK(hwnd && SetWindowSubclass(hwnd,subclass,3,(DWORD_PTR)0xfacedead12345678ull),11);
#ifdef COMCTL_NOTIFY
    sender=CreateWindowExW(0,type,NULL,WS_POPUP,1,1,5,5,NULL,NULL,NULL,NULL);
    CHECK(sender && sender!=hwnd,22);
    payload.value=value;
    CHECK(execute_SendNotify(hwnd,sender,code,&payload.header)==receipt+7 &&
          caught==1 && delivered==1 && payload.value==value+3 && DestroyWindow(sender),23);
#endif
    const MSG msg={.hwnd=hwnd,.message=WM_APP};
    CHECK(DispatchMessageW(&msg)==30 && follows==1,12);
#ifdef COMCTL_COMPACT_ALPHA
    paint_small=small; paint_large=large;
    MSG repaint={.hwnd=hwnd,.message=WM_APP+1};
    CHECK(DispatchMessageW(&repaint)==46,66);
    repaint.wParam=1;
    CHECK(DispatchMessageW(&repaint)==46,67);
#endif
    CHECK(RemoveWindowSubclass(hwnd,subclass,3) &&
          DispatchMessageW(&msg)==23 && follows==2 && DestroyWindow(hwnd),17);

    const HDC dc=CreateCompatibleDC(NULL);
    const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=1,.biHeight=-1,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    DWORD *pixels=NULL;
    HBITMAP target=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void **)&pixels,NULL,0);
    CHECK(dc && target && SelectObject(dc,target) && pixels,13);
    *pixels=0xff887766;
    /* The scoped image list provider rejects a selected memory DIB destination. */
    CHECK(!ImageList_Draw(small,0,dc,0,0,ILD_NORMAL) && *pixels==0xff887766 &&
          DeleteDC(dc) && DeleteObject(target),14);

    CHECK(ExecuteTestRetireShellImageLists() && !ImageList_GetImageCount(large) &&
          ImageList_GetImageCount(small)==2 && IImageList_Release(held)==0 &&
          !ImageList_GetImageCount(small),15);
    CHECK(!Shell_GetImageLists(&large,&small) && !large && !small,16);
    ExitProcess(42);
}
