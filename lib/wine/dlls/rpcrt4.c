/* Glue for Wine's UUID string functions. SPDX-License-Identifier: LGPL-2.1-or-later */
#define _RPCRT4_
/* Wine's input UUID is non-const in its definition; the PE ABI is identical. */
#define UuidToStringW SDK_UuidToStringW
#define UuidToStringA SDK_UuidToStringA
#define COBJMACROS
#include <windows.h>
#include <rpcproxy.h>
#include <rpc.h>
#include <rpcasync.h>
#undef UuidToStringW
#undef UuidToStringA
#include <stdarg.h>
#include "../../process/process-services.h"

unsigned GuiRequest(HWND, unsigned, unsigned, unsigned *);

static BOOL uuid_random(void *output, ULONG length)
{
    return GuiRequest(NULL, GUI_GUEST_RANDOM, length, output) != 0;
}

static UUID uuid_nil;
__declspec(dllimport) int __cdecl _vsnprintf(char *, size_t, const char *, va_list);

/* Both UuidToString functions format a 36-character UUID. */
static int uuid_format(char *buffer, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int count = _vsnprintf(buffer, 37, format, args);
    va_end(args);
    return count;
}

#define sprintf uuid_format
#define malloc(size) HeapAlloc(GetProcessHeap(), 0, (size))
#define free(ptr) do { if (ptr) HeapFree(GetProcessHeap(), 0, (ptr)); } while (0)
#include "wine-functions.inc"
#define TRACE(...) ((void)0)
#include "wine-uuid-create.inc"
#include "wine-uuid-parse.inc"
#include "rpcrt4-local-binding.h"
#include "rpcrt4-ndr-client.h"
#include "rpcrt4-local-server.h"
#include "rpcrt4-ndr-server.h"

/* Resolve in-process proxy class requests with Wine's factory. The guest
 * does not yet marshal interfaces through generated NDR proxy/stub pairs. */
static void init_psfactory(CStdPSFactoryBuffer *,const ProxyFileInfo **);
static const IID ps_unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID ps_factory={0xd5f569d0,0x593b,0x101a,{0xb5,0x69,8,0,0x2b,0x2d,0xbf,0x7a}};
#define IID_IUnknown ps_unknown
#define IID_IPSFactoryBuffer ps_factory
#define WARN(...) ((void)0)
#undef IsEqualGUID
#define IsEqualGUID(a,b) InlineIsEqualGUID(a,b)
typedef IPSFactoryBuffer *LPPSFACTORYBUFFER;
/* Some system MIDL tables use -1 in place of an IID lookup routine. */
static BOOL lookup_proxy_iid(const ProxyFileInfo *file,REFIID iid,int *index)
{
    if (file->pIIDLookupRtn && file->pIIDLookupRtn!=(PIIDLookup)(INT_PTR)-1)
        return file->pIIDLookupRtn(iid,index);
    if (!file->pStubVtblList) return FALSE;
    for (unsigned i=0;i<file->TableSize;i++) {
        const CInterfaceStubVtbl *stub=file->pStubVtblList[i];
        if (stub && stub->header.piid && IsEqualGUID(stub->header.piid,iid)) {
            *index=i;
            return TRUE;
        }
    }
    return FALSE;
}
#include "wine-psfactory.inc"

static HRESULT WINAPI create_proxy(IPSFactoryBuffer *factory,IUnknown *outer,REFIID iid,
                                   IRpcProxyBuffer **proxy,void **out)
{
    if (proxy) *proxy=NULL;
    if (out) *out=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI create_stub(IPSFactoryBuffer *factory,REFIID iid,IUnknown *server,IRpcStubBuffer **out)
{
    if (out) *out=NULL;
    return E_NOTIMPL;
}
static void init_psfactory(CStdPSFactoryBuffer *factory,const ProxyFileInfo **files)
{
    static const IPSFactoryBufferVtbl methods={
        CStdPSFactory_QueryInterface,CStdPSFactory_AddRef,CStdPSFactory_Release,create_proxy,create_stub
    };
    factory->pProxyFileList=files;
    factory->lpVtbl=&methods;
}
