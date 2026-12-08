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

static BOOL paint(HWND hwnd,BOOL appended,const char *marker)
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
    const BOOL s=ImageList_Draw(small,2,dc,64,20,ILD_NORMAL),l=ImageList_Draw(large,2,dc,84,4,ILD_NORMAL);
    if (!EndPaint(hwnd,&paint) || !ok || s!=appended || l!=appended) return FALSE;
    _cputs(marker);
    return TRUE;
}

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
    if (!hwnd || !paint(hwnd,FALSE,"pe-before")) return 16;
    if (ExecuteTestAppendPeImageListIcon(foreign,0,&index)!=E_INVALIDARG || index!=-1 ||
        ExecuteTestAppendPeImageListIcon(good,-1,&index)!=E_INVALIDARG || index!=-1 ||
        ExecuteTestAppendPeImageListIcon(missing,0,&index)!=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || index!=-1 ||
        ExecuteTestAppendPeImageListIcon(denied,0,&index)!=E_ACCESSDENIED || index!=-1 ||
        ExecuteTestAppendPeImageListIcon(bad,0,&index)!=HRESULT_FROM_WIN32(ERROR_BAD_FORMAT) || index!=-1 ||
        ImageList_GetImageCount(small)!=2 || ImageList_GetImageCount(large)!=2 ||
        !paint(hwnd,FALSE,"pe-rejected")) return 17;

    if (ExecuteTestAppendPeImageListIcon(good,0,&index)!=S_OK || index!=2) return 18;
    HIMAGELIST same_large=NULL,same_small=NULL;
    if (!Shell_GetImageLists(&same_large,&same_small) || same_large!=large || same_small!=small ||
        ImageList_GetImageCount(small)!=3 || ImageList_GetImageCount(large)!=3 ||
        ImageList_Destroy(small) || ImageList_Destroy(large) || !paint(hwnd,TRUE,"pe-committed"))
        return 19;
    if (!ExecuteTestRetireShellImageLists() ||
        ExecuteTestAppendPeImageListIcon(good,0,&index)!=E_ACCESSDENIED || index!=-1 ||
        ImageList_GetImageCount(large) || ImageList_GetImageCount(small)!=3 || IImageList_Release(held) ||
        ImageList_GetImageCount(small) || !DestroyWindow(hwnd)) return 20;
    return 42;
}
