#include <windows.h>
#include <winternl.h>
#include "win32-service.h"
#include "../../process/process-services.h"
#include <intrin.h>

/* The freestanding USER32 link has no CRT. Wine's message and menu
 * operations can lower to compiler-generated memory calls. */
void *memset(void *dst,int value,size_t n)
{
    __stosb(dst,(unsigned char)value,n);
    return dst;
}

void *memcpy(void *dst,const void *src,size_t n)
{
    __movsb(dst,src,n);
    return dst;
}

#define STR_INNER(x) #x
#define STR(x) STR_INNER(x)
__asm__(".text\n.globl _create_window_service@68\n_create_window_service@68:\nmov $" STR(CREATE_WINDOW_SERVICE) ",%eax\ncall *%fs:0xc0\nret $68");
extern HWND WINAPI create_window_service(DWORD,UNICODE_STRING *,UNICODE_STRING *,UNICODE_STRING *,
    DWORD,int,int,int,int,HWND,HMENU,HINSTANCE,void *,DWORD,HINSTANCE,const WCHAR *,BOOL);
static UNICODE_STRING string(LPCWSTR value)
{
    unsigned len=0;
    if (!IS_INTRESOURCE(value)) while (len<32766 && value[len]) ++len;
    return (UNICODE_STRING){len*2,(len+1)*2,(WCHAR *)value};
}
unsigned SurfaceOpen(LPCWSTR title,int w,int h,LPCWSTR cls,HMENU menu,DWORD style,DWORD ex,HWND owner,int x,int y)
{
    UNICODE_STRING name=string(cls), caption=string(title);
    return (UINT_PTR)create_window_service(ex,&name,NULL,&caption,style,x,y,w,h,owner,menu,NULL,NULL,0,NULL,NULL,TRUE);
}

unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
ULONG_PTR GuestWindowLong(HWND,INT,ULONG_PTR,UINT);

/* A style write calls the application's window procedure twice. Keep both
 * the stdcall callbacks and the mutable STYLESTRUCT on the PE32 stack. */
ULONG_PTR WindowStyleLong(HWND hwnd,INT offset,ULONG_PTR value,UINT action)
{
    if (action!=WINDOW_LONG_WRITE || (offset!=GWL_STYLE && offset!=GWL_EXSTYLE))
        return GuestWindowLong(hwnd,offset,value,action);

    unsigned reply[4];
    UINT op=offset==GWL_STYLE ? GUI_PREPARE_WINDOW_STYLE : GUI_PREPARE_WINDOW_EXSTYLE;
    if (!GuiRequest(hwnd,op,offset,reply)) goto invalid;
    if (reply[0]) goto failed;
    if (!reply[2] || reply[3]) goto invalid;
    WNDPROC proc=(WNDPROC)(UINT_PTR)reply[2];
    STYLESTRUCT style={reply[1],value};
    proc(hwnd,WM_STYLECHANGING,offset,(LPARAM)&style);

    /* The server rechecks the HWND after the callback, which can destroy
     * the window or modify styleNew. Report the style actually committed. */
    op=offset==GWL_STYLE ? GUI_WRITE_WINDOW_STYLE : GUI_WRITE_WINDOW_EXSTYLE;
    if (!GuiRequest(hwnd,op,style.styleNew,reply)) goto invalid;
    if (reply[0]) goto failed;
    style=(STYLESTRUCT){reply[1],reply[2]};
    proc(hwnd,WM_STYLECHANGED,offset,(LPARAM)&style);
    return reply[1];
invalid:
    reply[0]=ERROR_INVALID_WINDOW_HANDLE;
failed:
    SetLastError(reply[0]);
    return 0;
}
