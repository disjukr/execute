/* Shared plumbing for the classic Unicode report and tree controls. */
#ifndef EXECUTE_CLASSIC_VIEW_H
#define EXECUTE_CLASSIC_VIEW_H
#define _COMCTL32_
#include <windows.h>
#include <commctrl.h>
#include <limits.h>
#include "../comctl32-arrays/arrays.h"
#include "control-font.h"

static void *view_alloc(SIZE_T bytes)
{
    return HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,bytes);
}

static void view_free(void *ptr)
{
    if (ptr && ptr!=LPSTR_TEXTCALLBACKW) HeapFree(GetProcessHeap(),0,ptr);
}

static BOOL set_label(WCHAR **slot,const WCHAR *src,BOOL wide)
{
    WCHAR *value=(WCHAR *)src;
    if (src && src!=LPSTR_TEXTCALLBACKW) {
        int n=wide ? lstrlenW(src)+1 : MultiByteToWideChar(CP_ACP,0,(const char *)src,-1,NULL,0);
        if (n<=0 || !(value=view_alloc((SIZE_T)n*sizeof(*value)))) return FALSE;
        if (wide) lstrcpynW(value,src,n);
        else if (!MultiByteToWideChar(CP_ACP,0,(const char *)src,-1,value,n)) {
            view_free(value);
            return FALSE;
        }
    }
    view_free(*slot);
    *slot=value;
    return TRUE;
}

static int get_label(const WCHAR *text,WCHAR *out,int n,BOOL wide)
{
    if (!out || n<=0) return 0;
    if (!text || text==LPSTR_TEXTCALLBACKW) text=L"";
    if (wide) {
        lstrcpynW(out,text,n);
        return lstrlenW(out);
    }
    char *dest=(char *)out;
    int chars=lstrlenW(text);
    int len=0;
    while (chars && n>1 && !(len=WideCharToMultiByte(CP_ACP,0,text,chars,dest,n-1,NULL,NULL))) --chars;
    dest[len]=0;
    return len;
}

static LRESULT notify_owner(HWND hwnd,NMHDR *hdr,UINT code)
{
    hdr->hwndFrom=hwnd;
    hdr->idFrom=GetDlgCtrlID(hwnd);
    hdr->code=code;
    return SendMessageW(GetParent(hwnd),WM_NOTIFY,hdr->idFrom,(LPARAM)hdr);
}

static void send_click(HWND hwnd,UINT code,int i,int sub,POINT pt)
{
    NMITEMACTIVATE click={.iItem=i,.iSubItem=sub,.ptAction=pt};
    if (GetKeyState(VK_CONTROL)<0) click.uKeyFlags|=LVKF_CONTROL;
    if (GetKeyState(VK_SHIFT)<0) click.uKeyFlags|=LVKF_SHIFT;
    notify_owner(hwnd,&click.hdr,code);
}

static BOOL register_view(LPCWSTR name,WNDPROC proc)
{
    WNDCLASSW cls={.style=CS_GLOBALCLASS|CS_DBLCLKS|CS_HREDRAW|CS_VREDRAW,
        .lpfnWndProc=proc,.cbWndExtra=sizeof(void *),.hInstance=GetModuleHandleW(L"comctl32.dll"),
        .hCursor=LoadCursorW(NULL,MAKEINTRESOURCEW(32512)),.lpszClassName=name};
    return RegisterClassW(&cls) || GetLastError()==ERROR_CLASS_ALREADY_EXISTS;
}

static void view_fill(HDC dc,const RECT *rect,COLORREF rgb,int system)
{
    HBRUSH brush=rgb==CLR_DEFAULT || rgb==CLR_NONE ? NULL : CreateSolidBrush(rgb);
    FillRect(dc,rect,brush ? brush : GetSysColorBrush(system));
    if (brush) DeleteObject(brush);
}

static void view_arrow(HDC dc,LONG x,LONG y,BOOL open)
{
    HBRUSH ink=GetSysColorBrush(COLOR_WINDOWTEXT);
    for (int i=0;i<4;++i) {
        RECT line=open ? (RECT){x-3+i,y-2+i,x+4-i,y-1+i} : (RECT){x-2+i,y-3+i,x-1+i,y+4-i};
        FillRect(dc,&line,ink);
    }
}

static int view_icon(HDC dc,HIMAGELIST list,int image,const RECT *rect)
{
    int cx=0,cy=0;
    if (!list || !ImageList_GetIconSize(list,&cx,&cy)) return 0;
    if (image>=0) ImageList_Draw(list,image,dc,rect->left,(rect->top+rect->bottom-cy)/2,ILD_NORMAL);
    return cx+4;
}

static POINT view_point(LPARAM lp)
{
    POINT point={(short)LOWORD(lp),(short)HIWORD(lp)};
    return point;
}
#endif
