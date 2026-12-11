/* In-process handle and clipboard wire formats from Wine combase/usrmarshal.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _OLE32_
#include <windows.h>
#include <ole2.h>

static FARPROC clipboard_proc(const char *name)
{
    HMODULE user = GetModuleHandleW(L"user32.dll");
    if (!user) user = LoadLibraryW(L"user32.dll");
    return user ? GetProcAddress(user,name) : NULL;
}

static int format_name(UINT id,WCHAR *buffer,int count)
{
    int (WINAPI *get)(UINT,WCHAR *,int) = (void *)clipboard_proc("GetClipboardFormatNameW");
    return get ? get(id,buffer,count) : 0;
}

static UINT register_format(const WCHAR *name)
{
    UINT (WINAPI *reg)(const WCHAR *) = (void *)clipboard_proc("RegisterClipboardFormatW");
    return reg ? reg(name) : 0;
}

static void *wire_copy(void *dst,const void *src,SIZE_T size)
{
    for (SIZE_T i=0;i<size;++i) ((BYTE *)dst)[i]=((const BYTE *)src)[i];
    return dst;
}

#define ERR(...) ((void)0)
#define TRACE(...) ((void)0)
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
#define GetClipboardFormatNameW format_name
#define RegisterClipboardFormatW register_format
#define memcpy wire_copy
#include "wine-user-marshal.inc"

/* GDI objects may only travel by handle within this process. Remote
 * transfers require a bitmap or palette payload, never a local handle. */
static void require_local(ULONG *flags)
{
    if (LOWORD(*flags)!=MSHCTX_INPROC)
        RaiseException(RPC_S_INVALID_TAG,EXCEPTION_NONCONTINUABLE,0,NULL);
}

#define LOCAL_GDI(type) \
ULONG __RPC_USER type##_UserSize(ULONG *flags,ULONG size,type *value) \
{ require_local(flags); return handle_UserSize(flags,size,(HANDLE *)value); } \
BYTE *__RPC_USER type##_UserMarshal(ULONG *flags,BYTE *buffer,type *value) \
{ require_local(flags); return handle_UserMarshal(flags,buffer,(HANDLE *)value); } \
BYTE *__RPC_USER type##_UserUnmarshal(ULONG *flags,BYTE *buffer,type *value) \
{ require_local(flags); return handle_UserUnmarshal(flags,buffer,(HANDLE *)value); } \
void __RPC_USER type##_UserFree(ULONG *flags,type *value) \
{ handle_UserFree(flags,(HANDLE *)value); }

LOCAL_GDI(HBITMAP)
LOCAL_GDI(HPALETTE)
