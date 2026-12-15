/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Game Explorer COM server. Interface layout follows Wine include/gameux.idl,
 * which is absent from the cross SDK. Registration requires a GDF catalog. */
#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#include <windows.h>
#include <ole2.h>

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define malloc(size) HeapAlloc(GetProcessHeap(),0,(size))
#define free(ptr) HeapFree(GetProcessHeap(),0,(ptr))

static const CLSID CLSID_GameExplorer={0x9a5ea990,0x3034,0x4d6f,{0x91,0x28,0x01,0xf3,0xc6,0x10,0x22,0xbc}};
static const IID IID_IGameExplorer={0xe7b2fb72,0xd728,0x49b3,{0xa5,0xf2,0x18,0xeb,0xf5,0xf1,0x34,0x9e}};
static const IID IID_IGameExplorer2={0x86874aa7,0xa1ed,0x450d,{0xa7,0xeb,0xb8,0x9e,0x20,0xb2,0xff,0xf3}};
typedef UINT GAME_INSTALL_SCOPE;
typedef struct IGameExplorer { const struct IGameExplorerVtbl *lpVtbl; } IGameExplorer;
typedef struct IGameExplorer2 { const struct IGameExplorer2Vtbl *lpVtbl; } IGameExplorer2;

struct IGameExplorerVtbl {
    HRESULT (WINAPI *QueryInterface)(IGameExplorer *,REFIID,void **);
    ULONG (WINAPI *AddRef)(IGameExplorer *);
    ULONG (WINAPI *Release)(IGameExplorer *);
    HRESULT (WINAPI *AddGame)(IGameExplorer *,BSTR,BSTR,GAME_INSTALL_SCOPE,GUID *);
    HRESULT (WINAPI *RemoveGame)(IGameExplorer *,GUID);
    HRESULT (WINAPI *UpdateGame)(IGameExplorer *,GUID);
    HRESULT (WINAPI *VerifyAccess)(IGameExplorer *,BSTR,BOOL *);
};
struct IGameExplorer2Vtbl {
    HRESULT (WINAPI *QueryInterface)(IGameExplorer2 *,REFIID,void **);
    ULONG (WINAPI *AddRef)(IGameExplorer2 *);
    ULONG (WINAPI *Release)(IGameExplorer2 *);
    HRESULT (WINAPI *InstallGame)(IGameExplorer2 *,LPCWSTR,LPCWSTR,GAME_INSTALL_SCOPE);
    HRESULT (WINAPI *UninstallGame)(IGameExplorer2 *,LPCWSTR);
    HRESULT (WINAPI *CheckAccess)(IGameExplorer2 *,LPCWSTR,BOOL *);
};
#define IGameExplorer_AddRef(i) ((i)->lpVtbl->AddRef(i))
#define GAMEUX_RegisterGame(...) E_NOTIMPL
#define GAMEUX_RemoveRegistryRecord(...) E_NOTIMPL
#define GAMEUX_UpdateGame(...) E_NOTIMPL
static HRESULT WINAPI GameExplorer2Impl_InstallGame(IGameExplorer2 *i,LPCWSTR file,LPCWSTR dir,GAME_INSTALL_SCOPE scope)
{ return E_NOTIMPL; }
static HRESULT WINAPI GameExplorer2Impl_UninstallGame(IGameExplorer2 *i,LPCWSTR file) { return E_NOTIMPL; }

#include "wine-gameux.inc"

HRESULT WINAPI DllGetClassObject(REFCLSID class_id,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!IsEqualGUID(class_id,&CLSID_GameExplorer)) return CLASS_E_CLASSNOTAVAILABLE;
    return IClassFactory_QueryInterface(&gameexplorercf.IClassFactory_iface,iid,out);
}
