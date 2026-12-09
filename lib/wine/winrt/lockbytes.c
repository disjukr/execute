#define COBJMACROS
#define CONST_VTABLE
#define _OLE32_
#define INITGUID
#define __INLINE_ISEQUAL_GUID
#include <windows.h>
#include <ole2.h>
#include <string.h>

static void *lockbytes_copy(void *dest, const void *source, SIZE_T size)
{
    for (SIZE_T i = 0; i < size; i++) ((BYTE *)dest)[i] = ((const BYTE *)source)[i];
    return dest;
}

static void *lockbytes_fill(void *dest, int value, SIZE_T size)
{
    for (SIZE_T i = 0; i < size; i++) ((BYTE *)dest)[i] = value;
    return dest;
}

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)
#define FIXME(...) ((void)0)
#define memcpy lockbytes_copy
#define memset lockbytes_fill
#include "wine-lockbytes.inc"
