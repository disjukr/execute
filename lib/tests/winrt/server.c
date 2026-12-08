#define COBJMACROS
#include <windows.h>
#include <winstring.h>
#include <activation.h>

static const IID iid_unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID iid_inspectable={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
static const IID iid_factory={0x35,0,0,{0xc0,0,0,0,0,0,0,0x46}};

struct instance { IInspectable iface; volatile LONG refs; };
struct factory { IActivationFactory iface; volatile LONG refs; };
static volatile LONG live;

static BOOL equal(REFIID a,REFIID b)
{
    for (unsigned i=0;i<sizeof(*a);++i)
        if (((const BYTE *)a)[i]!=((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}
static BOOL class_eq(HSTRING s,const WCHAR *name)
{
    UINT32 n;
    const WCHAR *p=WindowsGetStringRawBuffer(s,&n);
    unsigned i=0;
    for (;i<n && name[i] && name[i]==p[i];++i) {}
    return i==n && !name[i];
}
static HRESULT WINAPI obj_query(IInspectable *iface,REFIID iid,void **out)
{
    *out=NULL;
    if (!equal(iid,&iid_unknown) && !equal(iid,&iid_inspectable)) return E_NOINTERFACE;
    *out=iface;
    IInspectable_AddRef(iface);
    return S_OK;
}
static ULONG WINAPI obj_add(IInspectable *iface) { return InterlockedIncrement(&((struct instance *)iface)->refs); }
static ULONG WINAPI obj_release(IInspectable *iface)
{
    LONG left=InterlockedDecrement(&((struct instance *)iface)->refs);
    if (!left) {
        HeapFree(GetProcessHeap(),0,iface);
        InterlockedDecrement(&live);
    }
    return left;
}
static HRESULT WINAPI obj_iids(IInspectable *iface,ULONG *n,IID **ids)
{
    *n=0; *ids=NULL; return S_OK;
}
static HRESULT WINAPI obj_name(IInspectable *iface,HSTRING *out)
{
    static const WCHAR name[]=L"Execute.Fixture.\uc708\ub3c4";
    return WindowsCreateString(name,ARRAYSIZE(name)-1,out);
}
static HRESULT WINAPI obj_trust(IInspectable *iface,TrustLevel *level)
{
    *level=BaseTrust; return S_OK;
}
static IInspectableVtbl object_vtbl={obj_query,obj_add,obj_release,obj_iids,obj_name,obj_trust};

static HRESULT WINAPI fac_query(IActivationFactory *iface,REFIID iid,void **out)
{
    *out=NULL;
    if (!equal(iid,&iid_unknown) && !equal(iid,&iid_inspectable) && !equal(iid,&iid_factory))
        return E_NOINTERFACE;
    *out=iface;
    IActivationFactory_AddRef(iface);
    return S_OK;
}
static ULONG WINAPI fac_add(IActivationFactory *iface) { return InterlockedIncrement(&((struct factory *)iface)->refs); }
static ULONG WINAPI fac_release(IActivationFactory *iface)
{
    LONG left=InterlockedDecrement(&((struct factory *)iface)->refs);
    if (!left) {
        HeapFree(GetProcessHeap(),0,iface);
        InterlockedDecrement(&live);
    }
    return left;
}
static HRESULT WINAPI fac_iids(IActivationFactory *iface,ULONG *n,IID **ids)
{ return obj_iids(NULL,n,ids); }
static HRESULT WINAPI fac_name(IActivationFactory *iface,HSTRING *out) { return obj_name(NULL,out); }
static HRESULT WINAPI fac_trust(IActivationFactory *iface,TrustLevel *level) { return obj_trust(NULL,level); }
static HRESULT WINAPI fac_activate(IActivationFactory *iface,IInspectable **out)
{
    *out=NULL;
    struct instance *obj=HeapAlloc(GetProcessHeap(),0,sizeof(*obj));
    if (!obj) return E_OUTOFMEMORY;
    obj->iface.lpVtbl=&object_vtbl;
    obj->refs=1;
    InterlockedIncrement(&live);
    *out=&obj->iface;
    return S_OK;
}
static IActivationFactoryVtbl factory_vtbl={fac_query,fac_add,fac_release,fac_iids,fac_name,fac_trust,fac_activate};
HRESULT WINAPI DllGetActivationFactory(HSTRING id,IActivationFactory **out)
{
    *out=NULL;
    if (!class_eq(id,L"Execute.Fixture.Counter") && !class_eq(id,L"Execute.Fixture.StaOnly") &&
        !class_eq(id,L"Execute.Fixture.MtaOnly")) return CLASS_E_CLASSNOTAVAILABLE;
    struct factory *fac=HeapAlloc(GetProcessHeap(),0,sizeof(*fac));
    if (!fac) return E_OUTOFMEMORY;
    fac->iface.lpVtbl=&factory_vtbl;
    fac->refs=1;
    InterlockedIncrement(&live);
    *out=&fac->iface;
    return S_OK;
}
LONG WINAPI ExecuteFixtureGetLiveCount(void) { return InterlockedCompareExchange(&live,0,0); }
