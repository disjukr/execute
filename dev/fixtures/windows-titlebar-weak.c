#define COBJMACROS
#include <windows.h>
#include <inspectable.h>
#include <weakreference.h>

static const IID title_iid={0x006d35e3,0xe1f1,0x431b,{0x95,8,0x29,0xb9,0x69,0x26,0xac,0x53}};
static IInspectable *app;
static IWeakReference *weak;

/* Stop at CreateView so the probe exercises CoreApplication.Run teardown
 * without requiring a desktop window or a XAML installation. */
static HRESULT WINAPI create_view(void *self,void **out)
{
    static const IID view3_iid={0x07ebe1b3,0xa4cf,0x4550,{0xab,0x70,0xb0,0x7e,0x85,0x33,0x0b,0xc8}};
    static const IID source_iid={0x38,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    typedef HRESULT (WINAPI *getter)(IInspectable *,IInspectable **);
    IInspectable *view,*view3,*title,*resolved;
    IWeakReferenceSource *source;
    if (((getter)((void **)app->lpVtbl)[12])(app,&view) ||
        IInspectable_QueryInterface(view,&view3_iid,(void **)&view3) ||
        ((getter)((void **)view3->lpVtbl)[7])(view3,&title)) ExitProcess(3);
    if (IInspectable_QueryInterface(title,&source_iid,(void **)&source) ||
        IWeakReferenceSource_GetWeakReference(source,&weak)) ExitProcess(4);
    IWeakReferenceSource_Release(source);
    if (IWeakReference_Resolve(weak,&title_iid,&resolved) || resolved!=title) ExitProcess(5);
    IInspectable_Release(resolved);
    IInspectable_Release(title);
    IInspectable_Release(view3);
    IInspectable_Release(view);
    *out=NULL;
    return E_ABORT;
}

void start(void)
{
    static const IID app_iid={0x0aacf7a4,0x5e1d,0x49df,{0x80,0x34,0xfb,0x6a,0x68,0xbc,0x5e,0xd1}};
    static const WCHAR name[]=L"Windows.ApplicationModel.Core.CoreApplication";
    HMODULE com=LoadLibraryW(L"combase.dll");
    HRESULT (WINAPI *init)(int)=(void *)GetProcAddress(com,"RoInitialize");
    HRESULT (WINAPI *make)(LPCWSTR,UINT32,HSTRING *)=(void *)GetProcAddress(com,"WindowsCreateString");
    HRESULT (WINAPI *factory)(HSTRING,REFIID,void **)=(void *)GetProcAddress(com,"RoGetActivationFactory");
    HSTRING id;
    if (!init || !make || !factory || FAILED(init(0)) || make(name,ARRAYSIZE(name)-1,&id) ||
        factory(id,&app_iid,(void **)&app)) ExitProcess(1);
    static void *methods[7]={[6]=create_view};
    void **source=methods;
    HRESULT (WINAPI *run)(IInspectable *,void *)=(void *)((void **)app->lpVtbl)[13];
    if (run(app,&source)!=E_ABORT || !weak) ExitProcess(2);
    IInspectable *resolved=app;
    if (IWeakReference_Resolve(weak,&title_iid,&resolved) || resolved) ExitProcess(6);
    IWeakReference_Release(weak);
    IInspectable_Release(app);
    ExitProcess(42);
}
