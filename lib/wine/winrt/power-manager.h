/* Windows.System.Power.IPowerManagerStatics for the virtual desktop.
 * Like GetSystemPowerStatus, there is no guest battery or saver policy.
 * Event subscriptions retain their delegates until revoked or torn down. */
static const WCHAR power_name[]=L"Windows.System.Power.PowerManager";
static const IID power_iid={0x1394825d,0x62ce,0x4364,{0x98,0xd5,0xaa,0x28,0xc7,0xfb,0xd1,0x5b}};
static IInspectable power_statics;
static HRESULT WINAPI power_query(IInspectable *self,REFIID iid,void **out)
{
    if (!iid || !out) return E_POINTER;
    *out=NULL;
    if (!agile_same_guid(iid,&agile_unknown) && !agile_same_guid(iid,&property_inspectable) &&
        !agile_same_guid(iid,&agile_marker) && !agile_same_guid(iid,&power_iid)) return E_NOINTERFACE;
    *out=self;
    IInspectable_AddRef(self);
    return S_OK;
}
static HRESULT WINAPI power_ids(IInspectable *self,ULONG *count,IID **ids)
{
    return dragdrop_copy_iids(&power_iid,1,count,ids);
}
static HRESULT WINAPI power_class(IInspectable *self,HSTRING *out)
{
    return WindowsCreateString(power_name,ARRAYSIZE(power_name)-1,out);
}
struct power_event {
    HRESULT (WINAPI *add)(IInspectable *,IUnknown *,struct lifetime_token *);
    HRESULT (WINAPI *remove)(IInspectable *,struct lifetime_token);
};
static struct list saver_events=LIST_INIT(saver_events);
static HRESULT WINAPI power_saver(IInspectable *self,INT *out)
{
    if (!out) return E_POINTER;
    *out=0 /* Disabled */;
    return S_OK;
}
static HRESULT WINAPI saver_subscribe(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&saver_events,handler,token);
}
static HRESULT WINAPI saver_unsubscribe(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&saver_events,&token);
}
static struct list battery_events=LIST_INIT(battery_events);
static HRESULT WINAPI power_battery(IInspectable *self,INT *out)
{
    if (!out) return E_POINTER;
    *out=0 /* NotPresent */;
    return S_OK;
}
static HRESULT WINAPI battery_subscribe(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&battery_events,handler,token);
}
static HRESULT WINAPI battery_unsubscribe(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&battery_events,&token);
}
static struct list supply_events=LIST_INIT(supply_events);
static HRESULT WINAPI power_supply(IInspectable *self,INT *out)
{
    if (!out) return E_POINTER;
    *out=2 /* Adequate */;
    return S_OK;
}
static HRESULT WINAPI supply_subscribe(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&supply_events,handler,token);
}
static HRESULT WINAPI supply_unsubscribe(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&supply_events,&token);
}
static struct list charge_events=LIST_INIT(charge_events);
static HRESULT WINAPI power_charge(IInspectable *self,INT *out)
{
    if (!out) return E_POINTER;
    *out=100;
    return S_OK;
}
static HRESULT WINAPI charge_subscribe(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&charge_events,handler,token);
}
static HRESULT WINAPI charge_unsubscribe(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&charge_events,&token);
}
static struct list remaining_events=LIST_INIT(remaining_events);
static HRESULT WINAPI power_remaining(IInspectable *self,INT64 *out)
{
    if (!out) return E_POINTER;
    *out=INT64_MAX;
    return S_OK;
}
static HRESULT WINAPI remaining_subscribe(IInspectable *self,IUnknown *handler,struct lifetime_token *token)
{
    if (!handler || !token) return E_INVALIDARG;
    return typed_event_handlers_append(&remaining_events,handler,token);
}
static HRESULT WINAPI remaining_unsubscribe(IInspectable *self,struct lifetime_token token)
{
    return typed_event_handlers_remove(&remaining_events,&token);
}
static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *saver)(IInspectable *,INT *);
    struct power_event saver_changed;
    HRESULT (WINAPI *battery)(IInspectable *,INT *);
    struct power_event battery_changed;
    HRESULT (WINAPI *supply)(IInspectable *,INT *);
    struct power_event supply_changed;
    HRESULT (WINAPI *charge)(IInspectable *,INT *);
    struct power_event charge_changed;
    HRESULT (WINAPI *remaining)(IInspectable *,INT64 *);
    struct power_event remaining_changed;
} power_methods={
    {power_query,app_view_add,app_view_release,power_ids,power_class,settings_trust},
    power_saver,{saver_subscribe,saver_unsubscribe},
    power_battery,{battery_subscribe,battery_unsubscribe},
    power_supply,{supply_subscribe,supply_unsubscribe},
    power_charge,{charge_subscribe,charge_unsubscribe},
    power_remaining,{remaining_subscribe,remaining_unsubscribe}
};
static IInspectable power_statics={&power_methods.base};
static void power_cleanup(void)
{
    release_typed_handlers(&saver_events);
    release_typed_handlers(&battery_events);
    release_typed_handlers(&supply_events);
    release_typed_handlers(&charge_events);
    release_typed_handlers(&remaining_events);
}
