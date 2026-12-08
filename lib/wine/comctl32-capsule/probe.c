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
static LRESULT CALLBACK original(HWND hwnd,UINT m,WPARAM w,LPARAM l)
{
    if (m==WM_APP) {++follows;return 23;}
    return DefWindowProcW(hwnd,m,w,l);
}
static LRESULT CALLBACK subclass(HWND hwnd,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data)
{
    CHECK(id==3 && data==(DWORD_PTR)0xfacedead12345678ull,20);
    if (m==WM_APP) return DefSubclassProc(hwnd,m,w,l)+7;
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
    const HMODULE ctl=GetModuleHandleW(L"comctl32.dll"),shell=GetModuleHandleW(L"shell32.dll");
    CHECK(ctl && shell,30);
    CHECK(GetProcAddress(shell,(const char *)71) &&
          GetProcAddress(shell,(const char *)71)==GetProcAddress(shell,"Shell_GetImageLists"),31);
    CHECK(GetProcAddress(ctl,(const char *)410) && GetProcAddress(ctl,(const char *)412) &&
          GetProcAddress(ctl,(const char *)413) &&
          GetProcAddress(ctl,(const char *)410)==GetProcAddress(ctl,"SetWindowSubclass") &&
          GetProcAddress(ctl,(const char *)412)==GetProcAddress(ctl,"RemoveWindowSubclass") &&
          GetProcAddress(ctl,(const char *)413)==GetProcAddress(ctl,"DefSubclassProc"),32);
    CHECK(GetProcAddress(ctl,(const char *)236) && GetProcAddress(ctl,(const char *)328) &&
          GetProcAddress(ctl,"CreatePropertySheetPageW") &&
          !GetProcAddress(ctl,(const char *)16) && !GetProcAddress(ctl,(const char *)341),33);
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
    const MSG msg={.hwnd=hwnd,.message=WM_APP};
    CHECK(DispatchMessageW(&msg)==30 && follows==1 && RemoveWindowSubclass(hwnd,subclass,3) &&
          DispatchMessageW(&msg)==23 && follows==2 && DestroyWindow(hwnd),12);

    const HDC dc=CreateCompatibleDC(NULL);
    const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=1,.biHeight=-1,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    DWORD *pixels=NULL;
    HBITMAP target=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void **)&pixels,NULL,0);
    CHECK(dc && target && SelectObject(dc,target) && pixels,13);
    *pixels=0xff887766;
    /* This one compact GDI plane carries real pair pixels but does not
     * expose GdiAlphaBlend: do not masquerade an opaque copy as alpha draw. */
    CHECK(!ImageList_Draw(small,0,dc,0,0,ILD_NORMAL) && *pixels==0xff887766 &&
          DeleteDC(dc) && DeleteObject(target),14);

    CHECK(ExecuteTestRetireShellImageLists() && !ImageList_GetImageCount(large) &&
          ImageList_GetImageCount(small)==2 && IImageList_Release(held)==0 &&
          !ImageList_GetImageCount(small),15);
    CHECK(!Shell_GetImageLists(&large,&small) && !large && !small,16);
    ExitProcess(42);
}
