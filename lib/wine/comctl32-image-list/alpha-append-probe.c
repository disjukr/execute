#define WIN32_LEAN_AND_MEAN
#define CONST_VTABLE
#include <windows.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include "alpha-pair.h"
#include "alpha-append.h"

extern int __cdecl _cputs(const char *);
static const IID iid_unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static UINT_PTR pair,tx;
static HIMAGELIST small,large,ordinary;
#define SMALL_A 0x80204010u
#define LARGE_A 0x5a353535u
#define SMALL_B 0xc8089010u
#define LARGE_B 0xe0203090u
#define PACK(a,b) ((UINT64)(a)|((UINT64)(b)<<32))

static BOOL plane(UINT_PTR cookie,UINT_PTR staging,UINT which,UINT edge,DWORD color)
{
    for(UINT i=0;i<edge*edge;i+=4) {
        const UINT64 low=PACK(color,color),high=i+4==edge*edge?PACK(color,0):low;
        if(!(staging ? ExecuteStageOwnedImageListAppendPixels(cookie,staging,which,4,low,high)
                     : ExecuteAppendOwnedImageListPixels(cookie,which,4,low,high))) return FALSE;
    }
    return TRUE;
}
static DWORD WINAPI foreign(void *unused)
{
    (void)unused;
    return !ExecuteBeginOwnedImageListAppend(pair,16,32) && !ExecuteBorrowOwnedImageListPair(pair,0) &&
       !ExecuteStageOwnedImageListAppendPixels(pair,tx,0,1,0,0) &&
       ExecuteCommitOwnedImageListAppend(pair,tx)==-1 && !ExecuteAbortOwnedImageListAppend(pair,tx) &&
       !ExecuteRetireOwnedImageListPair(pair) && !ImageList_GetImageCount(small) ? 42 : 1;
}
static BOOL paint(HWND hwnd,BOOL include_new,const char *marker)
{
    if(!InvalidateRect(hwnd,NULL,FALSE)) return FALSE;
    PAINTSTRUCT ps;
    HDC dc=BeginPaint(hwnd,&ps);
    if(!dc) return FALSE;
    RECT area={0,0,124,54};
    HBRUSH white=CreateSolidBrush(RGB(255,255,255));
    BOOL ok=white && FillRect(dc,&area,white) &&
        ImageList_Draw(small,0,dc,4,20,ILD_NORMAL) && ImageList_Draw(large,0,dc,28,4,ILD_NORMAL);
    if(white) DeleteObject(white);
    if(include_new) ok=ok && ImageList_Draw(small,1,dc,64,20,ILD_NORMAL) &&
        ImageList_Draw(large,1,dc,84,4,ILD_NORMAL);
    else ok=ok && !ImageList_Draw(small,1,dc,64,20,ILD_NORMAL) &&
        !ImageList_Draw(large,1,dc,84,4,ILD_NORMAL);
    ok=ok && ImageList_Draw(ordinary,0,dc,5,43,ILD_NORMAL);
    if(!EndPaint(hwnd,&ps) || !ok) return FALSE;
    _cputs(marker);
    return TRUE;
}
static BOOL normal_list(void)
{
    ordinary=ImageList_Create(2,2,ILC_COLOR32,0,0);
    int cx=0,cy=0;
    if(!ordinary || !ImageList_GetIconSize(ordinary,&cx,&cy) || cx!=2 || cy!=2 ||
       ExecuteBeginOwnedImageListAppend((UINT_PTR)ordinary,2,4)) return FALSE;
    const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=2,.biHeight=-2,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    DWORD *pixels=NULL;
    HBITMAP bitmap=CreateDIBSection(NULL,&info,DIB_RGB_COLORS,(void **)&pixels,NULL,0);
    if(!bitmap || !pixels) return FALSE;
    for(UINT i=0;i<4;i++) pixels[i]=0x00264c72u;
    BOOL ok=ImageList_Add(ordinary,bitmap,NULL)==0 && ImageList_GetImageCount(ordinary)==1;
    for(UINT i=0;i<4;i++) pixels[i]=0x00ffffffu;
    return DeleteObject(bitmap) && ok;
}
int start(void)
{
    if(ExecuteBeginOwnedImageListAppend(0,16,32) || !normal_list()) return 10;
    pair=ExecuteBeginOwnedImageListPair(16,32,1);
    if(!pair || ExecuteBeginOwnedImageListAppend(pair,16,32) ||
       !plane(pair,0,0,16,SMALL_A) || !plane(pair,0,1,32,LARGE_A) ||
       !ExecuteCommitOwnedImageListPair(pair)) return 12;
    small=ExecuteBorrowOwnedImageListPair(pair,0); large=ExecuteBorrowOwnedImageListPair(pair,1);
    if(!small || !large || small==large || ImageList_GetImageCount(small)!=1 ||
       ImageList_GetImageCount(large)!=1 || ImageList_Destroy(small) ||
       ExecuteBeginOwnedImageListAppend(pair,15,32) || ExecuteBeginOwnedImageListAppend(pair,16,31)) return 13;
    IImageList *a=NULL,*b=NULL;
    if(HIMAGELIST_QueryInterface(small,&iid_unknown,(void **)&a)!=S_OK ||
       HIMAGELIST_QueryInterface(large,&iid_unknown,(void **)&b)!=S_OK ||
       a!=(IImageList *)small || b!=(IImageList *)large) return 14;
    const UINT_PTR another=ExecuteBeginOwnedImageListPair(16,32,1);
    tx=ExecuteBeginOwnedImageListAppend(pair,16,32);
    if(!another || !tx || tx==pair || ExecuteBeginOwnedImageListAppend(pair,16,32) ||
       ExecuteStageOwnedImageListAppendPixels(another,tx,0,1,0,0) ||
       ExecuteCommitOwnedImageListAppend(another,tx)!=-1 || !ExecuteRetireOwnedImageListPair(another)) return 15;
    HANDLE peer=CreateThread(NULL,0,foreign,NULL,0,NULL);
    DWORD peer_result=0;
    if(!peer || WaitForSingleObject(peer,INFINITE)!=WAIT_OBJECT_0 ||
       !GetExitCodeThread(peer,&peer_result) || peer_result!=42 || !CloseHandle(peer)) return 16;
    if(ExecuteStageOwnedImageListAppendPixels(pair,tx,2,1,0,0) ||
       ExecuteStageOwnedImageListAppendPixels(pair,tx,0,0,0,0) ||
       ExecuteStageOwnedImageListAppendPixels(pair,tx,0,5,0,0) || !plane(pair,tx,0,16,SMALL_B) ||
       ExecuteStageOwnedImageListAppendPixels(pair,tx,0,1,0,0) ||
       ExecuteStageOwnedImageListAppendPixels(pair,tx,1,2,PACK(LARGE_B,0x00ffffffu),0) ||
       ExecuteCommitOwnedImageListAppend(pair,tx)!=-1 || ImageList_GetImageCount(small)!=1 ||
       ImageList_GetImageCount(large)!=1 || ExecuteTestReadOwnedImagePixel(pair,0,1,0,0) ||
       ExecuteTestReadOwnedImagePixel(pair,1,1,0,0)) return 17;
    WNDCLASSW wc={.lpfnWndProc=DefWindowProcW,.lpszClassName=L"Execute Pair Append Fixture"};
    if(!RegisterClassW(&wc)) return 18;
    HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"Paired tiles",WS_POPUP|WS_VISIBLE,
        10,10,124,54,NULL,NULL,NULL,NULL);
    if(!hwnd || !paint(hwnd,FALSE,"pair-before")) return 19;
    if(!plane(pair,tx,1,32,LARGE_B) || ExecuteCommitOwnedImageListAppend(pair,tx)!=1 ||
       ExecuteCommitOwnedImageListAppend(pair,tx)!=-1 || ExecuteAbortOwnedImageListAppend(pair,tx) ||
       ExecuteStageOwnedImageListAppendPixels(pair,tx,1,1,0,0) ||
       ExecuteBorrowOwnedImageListPair(pair,0)!=small || ExecuteBorrowOwnedImageListPair(pair,1)!=large ||
       ImageList_GetImageCount(small)!=2 || ImageList_GetImageCount(large)!=2) return 20;
    if(ExecuteTestReadOwnedImagePixel(pair,0,0,15,14)!=PACK(SMALL_A,1) ||
       ExecuteTestReadOwnedImagePixel(pair,1,0,31,30)!=PACK(LARGE_A,1) ||
       ExecuteTestReadOwnedImagePixel(pair,0,1,15,14)!=PACK(SMALL_B,1) ||
       ExecuteTestReadOwnedImagePixel(pair,1,1,31,30)!=PACK(LARGE_B,1) ||
       ExecuteTestReadOwnedImagePixel(pair,0,1,15,15)!=PACK(0,1) ||
       ExecuteTestReadOwnedImagePixel(pair,1,1,31,31)!=PACK(0,1) ||
       ExecuteTestReadOwnedImagePixel(pair,0,1,16,0) || ExecuteTestReadOwnedImagePixel(pair,1,1,32,0) ||
       !paint(hwnd,TRUE,"pair-committed")) return 21;
    const UINT_PTR abort=ExecuteBeginOwnedImageListAppend(pair,16,32);
    if(!abort || abort==tx || !plane(pair,abort,0,16,SMALL_A) ||
       !ExecuteAbortOwnedImageListAppend(pair,abort) || ExecuteAbortOwnedImageListAppend(pair,abort) ||
       ExecuteCommitOwnedImageListAppend(pair,abort)!=-1 ||
       ImageList_GetImageCount(small)!=2 || ImageList_GetImageCount(large)!=2) return 22;
    const UINT_PTR retiring=ExecuteBeginOwnedImageListAppend(pair,16,32);
    if(!retiring || retiring==abort || !plane(pair,retiring,1,32,LARGE_A) ||
       !ExecuteRetireOwnedImageListPair(pair) || ExecuteRetireOwnedImageListPair(pair) ||
       ExecuteCommitOwnedImageListAppend(pair,retiring)!=-1 || ExecuteAbortOwnedImageListAppend(pair,retiring) ||
       ExecuteBeginOwnedImageListAppend(pair,16,32) || ExecuteBorrowOwnedImageListPair(pair,0) ||
       ExecuteTestReadOwnedImagePixel(pair,0,0,0,0) || ImageList_Destroy(large) ||
       ImageList_GetImageCount(small)!=2 || ImageList_GetImageCount(large)!=2 ||
       !paint(hwnd,TRUE,"pair-retained")) return 23;
    if(a->lpVtbl->Release(a) || b->lpVtbl->Release(b) || ImageList_GetImageCount(small) ||
       ImageList_GetImageCount(large) || ImageList_Destroy(small) || ImageList_Destroy(large) ||
       !ImageList_Destroy(ordinary) || !DestroyWindow(hwnd)) return 24;
    return 42;
}
