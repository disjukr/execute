#include <windows.h>
#include <winternl.h>
#include "win32-service.h"
#include <intrin.h>

/* The freestanding USER32 link has no CRT. Variable-size copies in Wine's
 * message and input paths can still lower to a compiler memcpy call. */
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
