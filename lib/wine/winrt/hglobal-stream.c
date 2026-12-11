#define COBJMACROS
#define CONST_VTABLE
#define _OLE32_
#define INITGUID
#define __INLINE_ISEQUAL_GUID
#include <windows.h>
#include <objbase.h>
#include <string.h>

static void *stream_malloc(SIZE_T bytes)
{
    return HeapAlloc(GetProcessHeap(),0,bytes);
}

static void *stream_calloc(SIZE_T count,SIZE_T bytes)
{
    if (bytes && count>(SIZE_T)-1/bytes) return NULL;
    return HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,count*bytes);
}

static void stream_free(void *object)
{
    HeapFree(GetProcessHeap(),0,object);
}

static void *stream_copy(void *dst,const void *src,SIZE_T bytes)
{
    for (SIZE_T i=0;i<bytes;++i) ((BYTE *)dst)[i]=((const BYTE *)src)[i];
    return dst;
}

static void *stream_fill(void *dst,int value,SIZE_T bytes)
{
    for (SIZE_T i=0;i<bytes;++i) ((BYTE *)dst)[i]=value;
    return dst;
}

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)
#define malloc stream_malloc
#define calloc stream_calloc
#define free stream_free
#define memcpy stream_copy
#define memset stream_fill
#include "wine-hglobal-stream.inc"
