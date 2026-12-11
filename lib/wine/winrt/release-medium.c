#define COBJMACROS
#define _OLE32_
#include <windows.h>
#include <ole2.h>

static BOOL (WINAPI *medium_gdi(const char *name))(HANDLE)
{
    HMODULE gdi=GetModuleHandleW(L"gdi32.dll");
    return gdi ? (void *)GetProcAddress(gdi,name) : NULL;
}
#include "wine-release-medium.inc"
