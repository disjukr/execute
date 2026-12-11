#include <roapi.h>
#include <activation.h>
#include <weakreference.h>

struct ui_probe_color { BYTE a,r,g,b; };
struct ui_probe_token { INT64 value; };
struct ui_probe_size { FLOAT width,height; };
struct ui_probe_settings_vtbl {
    IInspectableVtbl base;
    FARPROC hand_preference;
    HRESULT (WINAPI *get_cursor)(IInspectable *,struct ui_probe_size *);
    HRESULT (WINAPI *get_scrollbar)(IInspectable *,struct ui_probe_size *);
};
struct ui_probe_settings3_vtbl {
    IInspectableVtbl base;
    HRESULT (WINAPI *get_color)(IInspectable *,INT,struct ui_probe_color *);
    HRESULT (WINAPI *add)(IInspectable *,IUnknown *,struct ui_probe_token *);
    HRESULT (WINAPI *remove)(IInspectable *,struct ui_probe_token);
};

struct ui_probe_handler {
    IUnknown iface;
    ULONG refs;
};

static HRESULT WINAPI ui_probe_query(IUnknown *iface,REFIID iid,void **out)
{
    (void)iface;
    (void)iid;
    *out=NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI ui_probe_addref(IUnknown *iface)
{
    return ++((struct ui_probe_handler *)iface)->refs;
}

static ULONG WINAPI ui_probe_release(IUnknown *iface)
{
    return --((struct ui_probe_handler *)iface)->refs;
}

static void check_ui_settings(BOOL custom_theme)
{
    static const IID factory_iid={0x00000035,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    static const IID settings_iid={0x85361600,0x1c63,0x4627,{0xbc,0xb1,0x3a,0x89,0xe0,0xbc,0x9c,0x55}};
    static const IID color_iid={0x03021be4,0x5254,0x4781,{0x81,0x94,0x51,0x68,0xf7,0xd0,0x6d,0x7b}};
    static const IID weak_source_iid={0x00000038,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    static IUnknownVtbl handler_vtbl={ui_probe_query,ui_probe_addref,ui_probe_release};
    struct ui_probe_handler handler={{&handler_vtbl},1};
    const WCHAR class_name[]=L"Windows.UI.ViewManagement.UISettings";
    HMODULE combase=LoadLibraryW(L"combase.dll");
    if (!combase) ExitProcess(2098);
    HRESULT (WINAPI *initialize)(RO_INIT_TYPE)=(void *)GetProcAddress(combase,"RoInitialize");
    void (WINAPI *uninitialize)(void)=(void *)GetProcAddress(combase,"RoUninitialize");
    HRESULT (WINAPI *new_string)(const WCHAR *,UINT32,HSTRING *)=(void *)GetProcAddress(combase,"WindowsCreateString");
    HRESULT (WINAPI *delete_string)(HSTRING)=(void *)GetProcAddress(combase,"WindowsDeleteString");
    HRESULT (WINAPI *factory_for)(HSTRING,REFIID,void **)=(void *)GetProcAddress(combase,"RoGetActivationFactory");
    IActivationFactory *factory;
    IInspectable *instance,*colors;
    HSTRING name;
    if (!initialize || !uninitialize || !new_string || !delete_string || !factory_for ||
        FAILED(initialize(RO_INIT_MULTITHREADED)) || new_string(class_name,ARRAYSIZE(class_name)-1,&name) ||
        factory_for(name,&factory_iid,(void **)&factory) || IActivationFactory_ActivateInstance(factory,&instance) ||
        IInspectable_QueryInterface(instance,&color_iid,(void **)&colors))
        ExitProcess(2099);
    delete_string(name);
    IActivationFactory_Release(factory);

    IInspectable *settings;
    struct ui_probe_size size;
    if (IInspectable_QueryInterface(instance,&settings_iid,(void **)&settings)) ExitProcess(2104);
    const struct ui_probe_settings_vtbl *metrics=(const void *)settings->lpVtbl;
    if (metrics->get_cursor(settings,&size) || size.width!=32.0f || size.height!=32.0f ||
        metrics->get_scrollbar(settings,&size) || size.width!=16.0f || size.height!=16.0f)
        ExitProcess(2105);
    IInspectable_Release(settings);

    struct ui_probe_color color;
    const struct ui_probe_settings3_vtbl *vtbl=(const void *)colors->lpVtbl;
    const BYTE bg=custom_theme ? 0 : 255;
    const BYTE fg=255-bg;
    if (vtbl->get_color(colors,0,&color) || color.a!=255 || color.r!=bg || color.g!=bg || color.b!=bg ||
        vtbl->get_color(colors,1,&color) || color.a!=255 || color.r!=fg || color.g!=fg || color.b!=fg ||
        vtbl->get_color(colors,5,&color) || color.a!=255 ||
        color.r!=(custom_theme ? 0x11 : 0x00) || color.g!=(custom_theme ? 0x22 : 0x78) ||
        color.b!=(custom_theme ? 0x33 : 0xd7))
        ExitProcess(2100);

    struct ui_probe_token first={0},second={0};
    if (vtbl->add(colors,&handler.iface,&first) || !first.value ||
        vtbl->add(colors,&handler.iface,&second) || !second.value || first.value==second.value ||
        handler.refs!=3 || vtbl->remove(colors,first) || handler.refs!=2)
        ExitProcess(2101);
    IWeakReferenceSource *source;
    IWeakReference *weak;
    if (IInspectable_QueryInterface(instance,&weak_source_iid,(void **)&source) ||
        IWeakReferenceSource_GetWeakReference(source,&weak))
        ExitProcess(2102);
    IWeakReferenceSource_Release(source);
    IInspectable_Release(colors);
    IInspectable_Release(instance);
    if (handler.refs!=1 || IWeakReference_Resolve(weak,&color_iid,&colors) || colors)
        ExitProcess(2103);
    IWeakReference_Release(weak);
    static const IID contrast_iid={0xfe0e8147,0xc4c0,0x4562,{0xb9,0x62,0x13,0x27,0xb5,0x2a,0xd5,0xb9}};
    const WCHAR contrast_class[]=L"Windows.UI.ViewManagement.AccessibilitySettings";
    IInspectable *contrast;
    if (new_string(contrast_class,ARRAYSIZE(contrast_class)-1,&name) ||
        factory_for(name,&factory_iid,(void **)&factory) || IActivationFactory_ActivateInstance(factory,&instance) ||
        IInspectable_QueryInterface(instance,&contrast_iid,(void **)&contrast)) ExitProcess(2106);
    delete_string(name);
    IActivationFactory_Release(factory);
    IInspectable_Release(instance);
    BOOLEAN enabled=TRUE;
    HRESULT (WINAPI *high_contrast)(IInspectable *,BOOLEAN *)=(void *)((void **)contrast->lpVtbl)[6];
    HRESULT (WINAPI *subscribe)(IInspectable *,IUnknown *,struct ui_probe_token *)=(void *)((void **)contrast->lpVtbl)[8];
    if (high_contrast(contrast,NULL)!=E_POINTER || high_contrast(contrast,&enabled) || enabled ||
        subscribe(contrast,&handler.iface,&first) || handler.refs!=2) ExitProcess(2107);
    IInspectable_Release(contrast);
    if (handler.refs!=1) ExitProcess(2108);
    uninitialize();
    FreeLibrary(combase);
}
