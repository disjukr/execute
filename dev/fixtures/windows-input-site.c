#define COBJMACROS
#include <windows.h>
#include <roapi.h>
#include <winstring.h>

static const IID statics_iid={0x73f80911,0x7a51,0x5b0f,{0x90,0x6b,0xf6,0x40,0x2e,0xa6,0xc3,0xcb}};
static const IID sink_iid={0x117e202d,0xa859,0x4c89,{0x87,0x3b,0xc2,0xaa,0x56,0x67,0x88,0xe3}};
static const IID unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static ULONG refs=1;
static ULONG WINAPI add(IUnknown *self) { return ++refs; }
static ULONG WINAPI drop(IUnknown *self) { return --refs; }
static HRESULT WINAPI query(IUnknown *self,REFIID iid,void **out)
{
    *out=NULL;
    for (unsigned i=0;i<sizeof(IID);++i)
        if (((const BYTE *)iid)[i]!=((const BYTE *)&sink_iid)[i]) return E_NOINTERFACE;
    *out=self;
    add(self);
    return S_OK;
}
static IUnknownVtbl sink_vt={query,add,drop};
struct factory_vt {
    IInspectableVtbl base;
    HRESULT (WINAPI *get)(IInspectable *,IUnknown *,IInspectable **);
};

void start(void)
{
    HMODULE dll=LoadLibraryW(L"combase.dll");
    __typeof__(&RoInitialize) init=(void *)GetProcAddress(dll,"RoInitialize");
    __typeof__(&RoUninitialize) uninit=(void *)GetProcAddress(dll,"RoUninitialize");
    __typeof__(&WindowsCreateStringReference) make=(void *)GetProcAddress(dll,"WindowsCreateStringReference");
    __typeof__(&RoGetActivationFactory) factory=(void *)GetProcAddress(dll,"RoGetActivationFactory");
    if (!init || !uninit || !make || !factory || init(RO_INIT_MULTITHREADED)!=S_OK) ExitProcess(1);
    static const WCHAR name[]=L"Windows.UI.Internal.Input.InputSite";
    HSTRING_HEADER header;
    HSTRING id;
    IInspectable *statics=NULL,*site=NULL;
    if (make(name,ARRAYSIZE(name)-1,&header,&id) ||
        factory(id,&statics_iid,(void **)&statics) || !statics) ExitProcess(2);
    const struct factory_vt *v=(const struct factory_vt *)statics->lpVtbl;
    IUnknown sink={&sink_vt},*identity=NULL;
    if (v->get(statics,NULL,&site)!=E_INVALIDARG || site ||
        v->get(statics,(IUnknown *)statics,&site)!=E_NOINTERFACE || site ||
        v->get(statics,&sink,NULL)!=E_POINTER || refs!=1) ExitProcess(3);
    if (v->get(statics,&sink,&site) || !site || refs!=2 ||
        IInspectable_QueryInterface(site,&unknown,(void **)&identity) || (void *)identity!=(void *)site)
        ExitProcess(4);
    if (IInspectable_Release(site)!=1 || refs!=2 || IUnknown_Release(identity) || refs!=1) ExitProcess(5);
    IInspectable_Release(statics);
    uninit();
    ExitProcess(42);
}
