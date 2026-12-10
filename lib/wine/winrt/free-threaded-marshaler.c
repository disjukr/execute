/* Wine's in-process IMarshal implementation. Standard RPC marshaling requires
 * the apartment channel and proxy manager paths. */
#define _OLE32_
#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#include <windows.h>
#include <objbase.h>

/* From the pinned Wine libs/uuid/uuid.c. */
DEFINE_GUID(CLSID_InProcFreeMarshaler,0x0000033a,0,0,0xc0,0,0,0,0,0,0,0x46);
DEFINE_GUID(CLSID_StdMarshal,0x00000017,0,0,0xc0,0,0,0,0,0,0,0x46);

static BOOL same_iid(REFIID a, REFIID b)
{
    for (SIZE_T i = 0; i < sizeof(*a); i++)
        if (((const BYTE *)a)[i] != ((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}

#undef IsEqualIID
#define IsEqualIID same_iid
#define malloc(size) HeapAlloc(GetProcessHeap(), 0, (size))
#define free(ptr) HeapFree(GetProcessHeap(), 0, (ptr))
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#include "wine-free-threaded-marshaler.inc"
