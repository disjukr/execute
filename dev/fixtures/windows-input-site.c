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
struct config_factory_vt {
    IInspectableVtbl base;
    HRESULT (WINAPI *get)(IInspectable *,IInspectable *,IInspectable **);
};
struct configuration_vt {
    IInspectableVtbl base;
    HRESULT (WINAPI *get_first)(IInspectable *,LONG *);
    HRESULT (WINAPI *put_first)(IInspectable *,LONG);
    HRESULT (WINAPI *get_second)(IInspectable *,LONG *);
    HRESULT (WINAPI *put_second)(IInspectable *,LONG);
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
    const IID site_iid={0xcfb32fa7,0x5399,0x5f3d,{0x82,0xba,0x96,0x41,0xf1,0x06,0xff,0xcd}};
    const IID config_iid={0x4c8421ca,0x3863,0x5236,{0xb0,0x9a,0x75,0x7c,0xf6,0x8c,0x5f,0xa5}};
    static const WCHAR config_name[]=L"Windows.UI.Internal.Input.ActivationConfigurationInputObject";
    IInspectable *config_factory=NULL,*config=NULL,*again=NULL,*typed=NULL;
    if (make(config_name,ARRAYSIZE(config_name)-1,&header,&id) ||
        factory(id,&config_iid,(void **)&config_factory) ||
        IUnknown_QueryInterface(identity,&site_iid,(void **)&typed) || typed!=site) ExitProcess(6);
    const struct config_factory_vt *cv=(const struct config_factory_vt *)config_factory->lpVtbl;
    if (cv->get(config_factory,typed,&config) ||
        cv->get(config_factory,typed,&again) || !config || config!=again) ExitProcess(7);
    IInspectable_Release(typed);
    IInspectable_Release(site);
    IUnknown_Release(identity);
    const struct configuration_vt *methods=(const struct configuration_vt *)config->lpVtbl;
    LONG value=-1;
    if (methods->get_first(config,NULL)!=E_POINTER || methods->get_first(config,&value) || value ||
        methods->put_first(config,2) || methods->put_second(config,1) ||
        methods->get_first(again,&value) || value!=2 || methods->get_second(again,&value) || value!=1)
        ExitProcess(8);
    if (IInspectable_Release(again)!=1 || refs!=2 || IInspectable_Release(config) || refs!=1) ExitProcess(5);
    IInspectable_Release(config_factory);
    IInspectable_Release(statics);
    uninit();
    ExitProcess(42);
}
