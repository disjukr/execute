/* View-scoped activity requests. No shell timeline service runs on the
 * guest desktop, so callbacks are retained until revocation or teardown. */
static const WCHAR activity_name[]=L"Windows.ApplicationModel.UserActivities.UserActivityRequestManager";
static const IID activity_statics_iid={0xc0392df1,0x224a,0x432c,{0x81,0xe5,0x0c,0x76,0xb4,0xc4,0xce,0xfa}};
static const IID activity_manager_iid={0x0c30be4e,0x903d,0x48d6,{0x82,0xd4,0x40,0x43,0xed,0x57,0x79,0x1b}};
static const IID activity_interop_iid={0xdd69f876,0x9699,0x4715,{0x90,0x95,0xe3,0x7e,0xa3,0x0d,0xfa,0x1b}};
static IInspectable activity_statics,activity_interop,activity_manager;
static struct list activity_requests=LIST_INIT(activity_requests);

static REFIID activity_interface(IInspectable *self)
{
    return self==&activity_manager ? &activity_manager_iid : &activity_statics_iid;
}
static HRESULT WINAPI activity_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out || !iid) return E_POINTER;
    *out=NULL;
    if (self!=&activity_manager && agile_same_guid(iid,&activity_interop_iid)) *out=&activity_interop;
    else if (!agile_same_guid(iid,&agile_unknown) && !agile_same_guid(iid,&property_inspectable) &&
        !agile_same_guid(iid,&agile_marker) && !agile_same_guid(iid,activity_interface(self))) return E_NOINTERFACE;
    else *out=self==&activity_manager ? self : &activity_statics;
    IInspectable_AddRef((IInspectable *)*out);
    return S_OK;
}
static HRESULT WINAPI activity_ids(IInspectable *self,ULONG *count,IID **ids)
{
    const IID statics[]={activity_statics_iid,activity_interop_iid};
    if (self!=&activity_manager) return dragdrop_copy_iids(statics,ARRAYSIZE(statics),count,ids);
    return dragdrop_copy_iids(activity_interface(self),1,count,ids);
}
static HRESULT WINAPI activity_class(IInspectable *self,HSTRING *out)
{
    return WindowsCreateString(activity_name,ARRAYSIZE(activity_name)-1,out);
}
static HRESULT WINAPI activity_current(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    IInspectable *view=NULL;
    HRESULT hr=app_view_current(&app_view_statics2,&view);
    if (FAILED(hr)) return hr;
    IInspectable_Release(view);
    return activity_query(&activity_manager,&activity_manager_iid,(void **)out);
}
static HRESULT WINAPI activity_for_window(IInspectable *self,HWND hwnd,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    HMODULE user=GetModuleHandleW(L"user32.dll");
    DWORD (WINAPI *thread)(HWND,LPDWORD)=user ? (void *)GetProcAddress(user,"GetWindowThreadProcessId") : NULL;
    DWORD pid=0;
    if (!thread || !thread(hwnd,&pid) || pid!=GetCurrentProcessId()) return E_INVALIDARG;
    return activity_query(&activity_manager,iid,out);
}
static HRESULT WINAPI activity_subscribe(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&activity_requests,handler,token);
}
static HRESULT WINAPI activity_unsubscribe(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&activity_requests,&token);
}
#define ACTIVITY_BASE {activity_query,app_view_add,app_view_release,activity_ids,activity_class,settings_trust}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *current)(IInspectable *,IInspectable **);
} activity_statics_methods={ACTIVITY_BASE,activity_current};
static const struct {
    IInspectableVtbl base;
    struct view_event_methods requested;
} activity_methods={ACTIVITY_BASE,{activity_subscribe,activity_unsubscribe}};
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *get_for_window)(IInspectable *,HWND,REFIID,void **);
} activity_interop_methods={ACTIVITY_BASE,activity_for_window};
#undef ACTIVITY_BASE
static IInspectable activity_interop={&activity_interop_methods.base};
static IInspectable activity_statics={&activity_statics_methods.base};
static IInspectable activity_manager={&activity_methods.base};
static void activity_cleanup(void)
{
    release_typed_handlers(&activity_requests);
}
