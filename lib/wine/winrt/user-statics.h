/* Share the local user with LaunchActivatedEventArgs. */
static const IID user_statics_ids[]={
    {0x155eb23b,0x242a,0x45e0,{0xa2,0xe9,0x31,0x71,0xfc,0x6a,0x7f,0xdd}},
    {0x74a37e11,0x2eb5,0x4487,{0xb0,0xd5,0x2c,0x67,0x90,0xe0,0x13,0xe9}}
};
static IInspectable user_factory,user_statics,user_statics2;
static HRESULT WINAPI user_factory_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out || !iid) return E_POINTER;
    *out=NULL;
    if (agile_same_guid(iid,&user_statics_ids[0])) *out=&user_statics;
    else if (agile_same_guid(iid,&user_statics_ids[1])) *out=&user_statics2;
    else if (agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&property_inspectable) ||
             agile_same_guid(iid,&agile_marker) || agile_same_guid(iid,&property_factory)) *out=&user_factory;
    else return E_NOINTERFACE;
    launch_add(self);
    return S_OK;
}
static HRESULT WINAPI user_factory_iids(IInspectable *self,ULONG *count,IID **ids)
{
    return dragdrop_copy_iids(user_statics_ids,ARRAYSIZE(user_statics_ids),count,ids);
}
static HRESULT WINAPI user_unsupported(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI user_filter(IInspectable *self,INT type,INT status,IInspectable **out)
{
    return user_unsupported(self,out);
}
static HRESULT WINAPI user_from_id(IInspectable *self,HSTRING id,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    UINT32 length=0;
    const WCHAR *text=WindowsGetStringRawBuffer(id,&length);
    return length==1 && text[0]=='0' ? launch_user(self,out) : S_OK;
}
#define USER_FACTORY_BASE {user_factory_query,launch_add,launch_release,user_factory_iids,local_user_name,settings_trust}
static const struct user_single_method {
    IInspectableVtbl base;
    HRESULT (WINAPI *get)(IInspectable *,IInspectable **);
} user_factory_methods={USER_FACTORY_BASE,user_unsupported},
  user_statics2_methods={USER_FACTORY_BASE,launch_user};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *watch)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *find)(IInspectable *,IInspectable **);
    HRESULT (WINAPI *by_type)(IInspectable *,ULONG_PTR,IInspectable **);
    HRESULT (WINAPI *by_status)(IInspectable *,INT,INT,IInspectable **);
    HRESULT (WINAPI *from_id)(IInspectable *,HSTRING,IInspectable **);
} user_statics_methods={USER_FACTORY_BASE,user_unsupported,user_unsupported,local_user_property,user_filter,user_from_id};
#undef USER_FACTORY_BASE
static IInspectable user_factory={&user_factory_methods.base};
static IInspectable user_statics={&user_statics_methods.base};
static IInspectable user_statics2={&user_statics2_methods.base};
