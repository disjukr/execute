#include <roapi.h>

struct core_lifetime_handler {
    IUnknown iface;
    ULONG refs;
};

static ULONG WINAPI core_handler_addref(IUnknown *iface)
{
    struct core_lifetime_handler *handler=(void *)iface;
    return ++handler->refs;
}

static ULONG WINAPI core_handler_release(IUnknown *iface)
{
    struct core_lifetime_handler *handler=(void *)iface;
    return --handler->refs;
}

static HRESULT WINAPI core_handler_query(IUnknown *iface,REFIID iid,void **out)
{
    static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (!InlineIsEqualGUID(iid,&unknown_id)) return E_NOINTERFACE;
    *out=iface;
    core_handler_addref(iface);
    return S_OK;
}

static void check_core_application_handlers(IInspectable *factory)
{
    static IUnknownVtbl methods={core_handler_query,core_handler_addref,core_handler_release};
    struct core_lifetime_handler first={{&methods},1}, second={{&methods},1};
    HRESULT (WINAPI *add)(IInspectable *,IUnknown *,INT64 *)=(void *)((void **)factory->lpVtbl)[11];
    HRESULT (WINAPI *remove)(IInspectable *,INT64)=(void *)((void **)factory->lpVtbl)[12];
    INT64 first_token=0, second_token=0;
    if (add(factory,&first.iface,&first_token) || !first_token || first.refs!=2 ||
        add(factory,&second.iface,&second_token) || !second_token || second_token==first_token ||
        second.refs!=2) ExitProcess(462);
    if (remove(factory,first_token) || first.refs!=1 || second.refs!=2 ||
        remove(factory,second_token) || second.refs!=1) ExitProcess(463);
    if (core_handler_release(&first.iface) || core_handler_release(&second.iface)) ExitProcess(464);
}

static void check_factory_cache_isolation(HMODULE combase,IInspectable *map,HSTRING key,IInspectable *factory)
{
    static const IID data_id={0x5612147b,0xe843,0x45e3,{0x94,0xd8,6,0x16,0x9e,0x3c,0x8e,0x17}};
    static const IID value_id={0x629bdbc8,0xd932,0x4ff4,{0x96,0xb9,0x8d,0x96,0xc5,0xc1,0xe8,0x58}};
    static const IID map_id={0x1b0d3570,0x0877,0x5ec2,{0x8a,0x2c,0x3b,0x95,0x39,0x50,0x6a,0xca}};
    static const WCHAR data_name[]=L"Windows.Storage.ApplicationData";
    static const WCHAR value_name[]=L"Windows.Foundation.PropertyValue";
    HRESULT (WINAPI *activate)(HSTRING,REFIID,void **)=(void *)required(combase,"RoGetActivationFactory");
    HRESULT (WINAPI *make)(LPCWSTR,UINT32,HSTRING *)=(void *)required(combase,"WindowsCreateString");
    HRESULT (WINAPI *drop)(HSTRING)=(void *)required(combase,"WindowsDeleteString");
    IInspectable *statics,*data,*container,*values,*local,*box_statics,*boxed,*found;
    HSTRING cls;
    BOOLEAN replaced;

    if (make(data_name,ARRAYSIZE(data_name)-1,&cls) ||
        activate(cls,&data_id,(void **)&statics) || !statics) ExitProcess(465);
    drop(cls);
    HRESULT (WINAPI *current)(IInspectable *,IInspectable **)=(void *)((void **)statics->lpVtbl)[6];
    HRESULT hr=current(statics,&data);
    statics->lpVtbl->Release(statics);
    if (hr==HRESULT_FROM_WIN32(APPMODEL_ERROR_NO_PACKAGE)) return;
    if (hr || !data) ExitProcess(466);

    HRESULT (WINAPI *local_settings)(IInspectable *,IInspectable **)=(void *)((void **)data->lpVtbl)[10];
    if (local_settings(data,&container) || !container) ExitProcess(467);
    HRESULT (WINAPI *get_values)(IInspectable *,IInspectable **)=(void *)((void **)container->lpVtbl)[8];
    if (get_values(container,&values) || !values ||
        values->lpVtbl->QueryInterface(values,&map_id,(void **)&local) || !local) ExitProcess(468);
    values->lpVtbl->Release(values);
    container->lpVtbl->Release(container);
    data->lpVtbl->Release(data);

    HRESULT (WINAPI *lookup)(IInspectable *,HSTRING,IInspectable **)=(void *)((void **)local->lpVtbl)[6];
    HRESULT (WINAPI *insert)(IInspectable *,HSTRING,IInspectable *,BOOLEAN *)=(void *)((void **)local->lpVtbl)[10];
    HRESULT (WINAPI *remove)(IInspectable *,HSTRING)=(void *)((void **)local->lpVtbl)[11];
    if (lookup(local,key,&found) || found || insert(local,key,factory,&replaced)!=E_INVALIDARG ||
        make(value_name,ARRAYSIZE(value_name)-1,&cls) ||
        activate(cls,&value_id,(void **)&box_statics) || !box_statics) ExitProcess(469);
    drop(cls);
    HRESULT (WINAPI *box_uint32)(IInspectable *,UINT32,IInspectable **)=(void *)((void **)box_statics->lpVtbl)[11];
    if (box_uint32(box_statics,42,&boxed) || !boxed || insert(local,key,boxed,&replaced) || replaced ||
        lookup(local,key,&found) || found!=boxed) ExitProcess(470);
    found->lpVtbl->Release(found);
    lookup=(void *)((void **)map->lpVtbl)[6];
    if (lookup(map,key,&found) || found!=factory || remove(local,key)) ExitProcess(471);
    found->lpVtbl->Release(found);
    local->lpVtbl->Release(local);
    boxed->lpVtbl->Release(boxed);
    box_statics->lpVtbl->Release(box_statics);
}

static void check_core_application_lifetime(HMODULE combase,IInspectable *window_statics)
{
    static const IID app_id={0x0aacf7a4,0x5e1d,0x49df,{0x80,0x34,0xfb,0x6a,0x68,0xbc,0x5e,0xd1}};
    static const IID lifetime_id={0x17b0e613,0x942a,0x422d,{0x90,0x4c,0xf9,0x0d,0xc7,0x1a,0x7d,0xae}};
    static const IID map_id={0x1b0d3570,0x0877,0x5ec2,{0x8a,0x2c,0x3b,0x95,0x39,0x50,0x6a,0xca}};
    static const WCHAR class_name[]=L"Windows.ApplicationModel.Core.CoreApplication";
    static const WCHAR key_name[]=L"Execute.CoreApplication.LifetimeProbe";
    HRESULT (WINAPI *activate)(HSTRING,REFIID,void **)=(void *)required(combase,"RoGetActivationFactory");
    HRESULT (WINAPI *make)(LPCWSTR,UINT32,HSTRING *)=(void *)required(combase,"WindowsCreateString");
    HRESULT (WINAPI *drop)(HSTRING)=(void *)required(combase,"WindowsDeleteString");
    IInspectable *factory,*collection,*map,*other_collection,*other_map,*value;
    HSTRING cls,key,lookup_key;
    BOOLEAN replaced=TRUE;

    if (make(class_name,ARRAYSIZE(class_name)-1,&cls) ||
        activate(cls,&lifetime_id,(void **)&factory) || !factory)
        ExitProcess(456);
    IInspectable *app,*lifetime,*properties,*property_map;
    if (activate(cls,&app_id,(void **)&app) ||
        app->lpVtbl->QueryInterface(app,&lifetime_id,(void **)&lifetime) || lifetime!=factory) ExitProcess(474);
    lifetime->lpVtbl->Release(lifetime);
    HRESULT (WINAPI *get_properties)(IInspectable *,IInspectable **)=(void *)((void **)app->lpVtbl)[11];
    if (get_properties(app,&properties) ||
        properties->lpVtbl->QueryInterface(properties,&map_id,(void **)&property_map)) ExitProcess(475);
    properties->lpVtbl->Release(properties);
    app->lpVtbl->Release(app);
    drop(cls);
    HRESULT (WINAPI *get_collection)(IInspectable *,IInspectable **)=(void *)((void **)factory->lpVtbl)[7];
    if (get_collection(factory,&collection) || !collection ||
        collection->lpVtbl->QueryInterface(collection,&map_id,(void **)&map) || !map) ExitProcess(457);
    collection->lpVtbl->Release(collection);
    HRESULT (WINAPI *lookup)(IInspectable *,HSTRING,IInspectable **)=(void *)((void **)map->lpVtbl)[6];
    HRESULT (WINAPI *insert)(IInspectable *,HSTRING,IInspectable *,BOOLEAN *)=(void *)((void **)map->lpVtbl)[10];
    HRESULT (WINAPI *remove)(IInspectable *,HSTRING)=(void *)((void **)map->lpVtbl)[11];

    if (make(key_name,ARRAYSIZE(key_name)-1,&key) || lookup(map,key,&value)!=E_BOUNDS ||
        insert(map,key,window_statics,&replaced) || replaced) ExitProcess(458);
    if (lookup(property_map,key,&value)!=E_BOUNDS || insert(property_map,key,factory,&replaced) || replaced ||
        remove(property_map,key)) ExitProcess(476);
    property_map->lpVtbl->Release(property_map);
    drop(key);
    map->lpVtbl->Release(map);

    if (make(key_name,ARRAYSIZE(key_name)-1,&lookup_key) || get_collection(factory,&other_collection) || !other_collection ||
        other_collection->lpVtbl->QueryInterface(other_collection,&map_id,(void **)&other_map) || !other_map ||
        lookup(other_map,lookup_key,&value) || value!=window_statics) ExitProcess(459);
    other_collection->lpVtbl->Release(other_collection);
    value->lpVtbl->Release(value);
    if (insert(other_map,lookup_key,factory,&replaced) || !replaced ||
        lookup(other_map,lookup_key,&value) || value!=factory) ExitProcess(460);
    value->lpVtbl->Release(value);
    check_factory_cache_isolation(combase,other_map,lookup_key,factory);
    if (remove(other_map,lookup_key) || lookup(other_map,lookup_key,&value)!=E_BOUNDS ||
        remove(other_map,lookup_key)!=E_BOUNDS) ExitProcess(461);
    other_map->lpVtbl->Release(other_map);
    drop(lookup_key);
    check_core_application_handlers(factory);
    factory->lpVtbl->Release(factory);
}

static void check_classic_core_window(HMODULE combase)
{
    static const IID statics_id={0x4d239005,0x3c2a,0x41b1,{0x90,0x22,0x53,0x6b,0xb9,0xcf,0x93,0xb1}};
    static const WCHAR name[]=L"Windows.UI.Core.CoreWindow";
    HRESULT (WINAPI *activate)(HSTRING,REFIID,void **)=(void *)required(combase,"RoGetActivationFactory");
    HRESULT (WINAPI *make)(LPCWSTR,UINT32,HSTRING *)=(void *)required(combase,"WindowsCreateString");
    HRESULT (WINAPI *drop)(HSTRING)=(void *)required(combase,"WindowsDeleteString");
    const WCHAR *(WINAPI *raw)(HSTRING,UINT32 *)=(void *)required(combase,"WindowsGetStringRawBuffer");
    void (WINAPI *free_memory)(void *)=(void *)required(combase,"CoTaskMemFree");
    IInspectable *statics=NULL, *window=(void *)1;
    HSTRING cls, returned;
    if (make(name,ARRAYSIZE(name)-1,&cls) || activate(cls,&statics_id,(void **)&statics) || !statics)
        ExitProcess(451);
    drop(cls);
    HRESULT (WINAPI *get_window)(IInspectable *,IInspectable **)=(void *)((void **)statics->lpVtbl)[6];
    if (get_window(statics,&window) != S_OK || window || get_window(statics,NULL) != E_POINTER)
        ExitProcess(452);
    TrustLevel trust;
    IID *iids;
    ULONG count=0;
    if (statics->lpVtbl->GetIids(statics,&count,&iids) || count!=1 ||
        !InlineIsEqualGUID(iids,&statics_id) || statics->lpVtbl->GetTrustLevel(statics,&trust) ||
        trust!=BaseTrust || statics->lpVtbl->GetRuntimeClassName(statics,&returned))
        ExitProcess(453);
    UINT32 length;
    const WCHAR *text=raw(returned,&length);
    if (!text || length!=ARRAYSIZE(name)-1) ExitProcess(454);
    for (unsigned i=0;i<=length;i++) if (text[i]!=name[i]) ExitProcess(454);
    drop(returned);
    free_memory(iids);
    HMODULE shcore=LoadLibraryW(L"shcore.dll");
    HRESULT (WINAPI *get_scale)(IUnknown *,int *)=(void *)GetProcAddress(shcore,MAKEINTRESOURCEA(265));
    int scale=0;
    if (!get_scale || get_scale(NULL,&scale)!=S_OK || scale!=100 ||
        get_scale(NULL,NULL)!=E_POINTER || get_scale((IUnknown *)statics,&scale)!=E_NOINTERFACE)
        ExitProcess(455);
    FreeLibrary(shcore);
    check_core_application_lifetime(combase,statics);
    statics->lpVtbl->Release(statics);
}
