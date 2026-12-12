/* One foreground launch, delivered on the main CoreDispatcher thread.
 * The immutable arguments can be retained after the event returns. */
static const IID launch_ids[]={
    {0xcf651713,0xcd08,0x4fd8,{0xb6,0x97,0xa2,0x81,0xb6,0x54,0x4e,0x2e}},
    {0xfbc93e26,0xa14a,0x4b4f,{0x82,0xb0,0x33,0xbe,0xd9,0x20,0xaf,0x52}},
    {0x0fd37ebc,0x9dc9,0x46b5,{0x9a,0xce,0xbd,0x95,0xd4,0x56,0x53,0x45}},
    {0x0c44717b,0x19f7,0x48d6,{0xb0,0x46,0xcf,0x22,0x82,0x6e,0xaa,0x74}},
    {0x1cf09b9e,0x9962,0x4936,{0x80,0xff,0xaf,0xc8,0xe8,0xae,0x5c,0x8c}},
    {0x930cef4b,0xb829,0x40fc,{0x88,0xf4,0x85,0x13,0xe8,0xa6,0x47,0x38}}
};
static IInspectable launch_objects[ARRAYSIZE(launch_ids)];
static LONG launch_refs=1,launch_pending;
static ULONG WINAPI launch_add(IInspectable *self) { return InterlockedIncrement(&launch_refs); }
static ULONG WINAPI launch_release(IInspectable *self) { return InterlockedDecrement(&launch_refs); }
static HRESULT WINAPI launch_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out || !iid) return E_POINTER;
    *out=NULL;
    if (agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&property_inspectable) ||
        agile_same_guid(iid,&agile_marker)) *out=&launch_objects[0];
    else for (unsigned i=0;i<ARRAYSIZE(launch_ids);i++)
        if (agile_same_guid(iid,&launch_ids[i])) { *out=&launch_objects[i]; break; }
    if (!*out) return E_NOINTERFACE;
    launch_add(self);
    return S_OK;
}
static HRESULT WINAPI launch_iids(IInspectable *self,ULONG *count,IID **ids)
{
    if (!count || !ids) return E_POINTER;
    *count=0;
    *ids=CoTaskMemAlloc(sizeof(launch_ids));
    if (!*ids) return E_OUTOFMEMORY;
    string_copy(*ids,launch_ids,sizeof(launch_ids));
    *count=ARRAYSIZE(launch_ids);
    return S_OK;
}
static HRESULT WINAPI launch_name(IInspectable *self,HSTRING *out)
{
    static const WCHAR name[]=L"Windows.ApplicationModel.Activation.LaunchActivatedEventArgs";
    return WindowsCreateString(name,ARRAYSIZE(name)-1,out);
}
static HRESULT WINAPI launch_zero(IInspectable *self,INT *out)
{
    if (!out) return E_POINTER;
    *out=0;
    return S_OK;
}
static HRESULT WINAPI launch_absent(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return S_OK;
}
static HRESULT WINAPI launch_arguments(IInspectable *self,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return S_OK;
}
static HRESULT WINAPI launch_tile(IInspectable *self,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    WCHAR name[MAX_PATH];
    UINT32 length=ARRAYSIZE(name);
    LONG status=GetCurrentApplicationUserModelId(&length,name);
    if (status) return HRESULT_FROM_WIN32(status);
    UINT32 start=0;
    for (UINT32 i=0;i+1<length;i++) if (name[i]=='!') start=i+1;
    return WindowsCreateString(name+start,length-1-start,out);
}
static HRESULT WINAPI launch_prelaunch(IInspectable *self,BYTE *out)
{
    if (!out) return E_POINTER;
    *out=FALSE;
    return S_OK;
}
/* The desktop host does not paint a separate splash image. Its launch
 * surface lasts until control returns from the initial activation. */
static const IID splash_iid={0xca4d975c,0xd4d6,0x43f0,{0x97,0xc0,0x08,0x33,0xc6,0x39,0x1c,0x24}};
static struct list splash_handlers=LIST_INIT(splash_handlers);
static HRESULT WINAPI splash_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out || !iid) return E_POINTER;
    *out=NULL;
    if (!agile_same_guid(iid,&agile_unknown) && !agile_same_guid(iid,&property_inspectable) &&
        !agile_same_guid(iid,&agile_marker) && !agile_same_guid(iid,&splash_iid)) return E_NOINTERFACE;
    *out=self;
    launch_add(self);
    return S_OK;
}
static HRESULT WINAPI splash_iids(IInspectable *self,ULONG *count,IID **ids)
{
    if (!count || !ids) return E_POINTER;
    *count=0;
    *ids=CoTaskMemAlloc(sizeof(splash_iid));
    if (!*ids) return E_OUTOFMEMORY;
    **ids=splash_iid;
    *count=1;
    return S_OK;
}
static HRESULT WINAPI splash_name(IInspectable *self,HSTRING *out)
{
    static const WCHAR name[]=L"Windows.ApplicationModel.Activation.SplashScreen";
    return WindowsCreateString(name,ARRAYSIZE(name)-1,out);
}
struct splash_rect { float x,y,width,height; };
static HRESULT WINAPI splash_location(IInspectable *self,struct splash_rect *out)
{
    if (!out) return E_POINTER;
    *out=(struct splash_rect){0};
    return S_OK;
}
static HRESULT WINAPI splash_register(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&splash_handlers,handler,token);
}
static HRESULT WINAPI splash_revoke(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&splash_handlers,&token);
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *location)(IInspectable *,struct splash_rect *);
    HRESULT (WINAPI *add)(IInspectable *,IUnknown *,struct lifetime_token *);
    HRESULT (WINAPI *remove)(IInspectable *,struct lifetime_token);
} splash_methods={
    {splash_query,launch_add,launch_release,splash_iids,splash_name,settings_trust},
    splash_location,splash_register,splash_revoke
};
static IInspectable splash_screen={&splash_methods.base};
static HRESULT WINAPI launch_splash(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=&splash_screen;
    IInspectable_AddRef(*out);
    return S_OK;
}
#define LAUNCH_BASE {launch_query,launch_add,launch_release,launch_iids,launch_name,settings_trust}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *kind)(IInspectable *,INT *);
    HRESULT (WINAPI *previous)(IInspectable *,INT *);
    HRESULT (WINAPI *splash)(IInspectable *,IInspectable **);
} activated_methods={LAUNCH_BASE,launch_zero,launch_zero,launch_splash};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *arguments)(IInspectable *,HSTRING *);
    HRESULT (WINAPI *tile)(IInspectable *,HSTRING *);
} launch_methods={LAUNCH_BASE,launch_arguments,launch_tile};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *tile_info)(IInspectable *,IInspectable **);
} launch2_methods={LAUNCH_BASE,launch_absent};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *prelaunch)(IInspectable *,BYTE *);
} prelaunch_methods={LAUNCH_BASE,launch_prelaunch};
/* A single local user per guest. The non-roaming identifier is local to
 * this profile and does not expose a Windows account name or SID. */
static const IID local_user_iid={0xdf9a26c6,0xe746,0x4bcd,{0xb5,0xd4,0x12,0x01,0x03,0xc4,0x20,0x9b}};
static HRESULT WINAPI local_user_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out || !iid) return E_POINTER;
    *out=NULL;
    if (!agile_same_guid(iid,&agile_unknown) && !agile_same_guid(iid,&property_inspectable) &&
        !agile_same_guid(iid,&agile_marker) && !agile_same_guid(iid,&local_user_iid)) return E_NOINTERFACE;
    *out=self;
    launch_add(self);
    return S_OK;
}
static HRESULT WINAPI local_user_iids(IInspectable *self,ULONG *count,IID **ids)
{
    if (!count || !ids) return E_POINTER;
    *count=0;
    *ids=CoTaskMemAlloc(sizeof(local_user_iid));
    if (!*ids) return E_OUTOFMEMORY;
    **ids=local_user_iid;
    *count=1;
    return S_OK;
}
static HRESULT WINAPI local_user_name(IInspectable *self,HSTRING *out)
{
    static const WCHAR name[]=L"Windows.System.User";
    return WindowsCreateString(name,ARRAYSIZE(name)-1,out);
}
static HRESULT WINAPI local_user_id(IInspectable *self,HSTRING *out)
{
    return WindowsCreateString(L"0",1,out);
}
static HRESULT WINAPI local_user_status(IInspectable *self,INT *out)
{
    if (!out) return E_POINTER;
    *out=1; /* LocallyAuthenticated */
    return S_OK;
}
static HRESULT WINAPI local_user_property(IInspectable *self,ULONG_PTR key,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *id)(IInspectable *,HSTRING *);
    HRESULT (WINAPI *status)(IInspectable *,INT *);
    HRESULT (WINAPI *type)(IInspectable *,INT *);
    HRESULT (WINAPI *async[3])(IInspectable *,ULONG_PTR,IInspectable **);
} local_user_methods={
    {local_user_query,launch_add,launch_release,local_user_iids,local_user_name,settings_trust},
    local_user_id,local_user_status,launch_zero,{local_user_property,local_user_property,local_user_property}
};
static IInspectable local_user={&local_user_methods.base};
static HRESULT WINAPI launch_user(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=&local_user;
    IInspectable_AddRef(*out);
    return S_OK;
}

static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *user)(IInspectable *,IInspectable **);
} launch_user_methods={LAUNCH_BASE,launch_user};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *shown_view)(IInspectable *,INT *);
} launch_view_methods={LAUNCH_BASE,launch_zero};
#undef LAUNCH_BASE
static IInspectable launch_objects[ARRAYSIZE(launch_ids)]={
    {&activated_methods.base},{&launch_methods.base},{&launch2_methods.base},{&prelaunch_methods.base},
    {&launch_user_methods.base},{&launch_view_methods.base}
};
