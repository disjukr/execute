DEFINE_IINSPECTABLE( uisettings6, IUISettings6, struct uisettings, IUISettings_iface );

#define UI_EVENT6(name,kind) \
static HRESULT WINAPI uisettings6_add_##name(IUISettings6 *iface,IUnknown *handler,EventRegistrationToken *token) \
{ return add_ui_settings_event(&impl_from_IUISettings6(iface)->events,kind,handler,token); } \
static HRESULT WINAPI uisettings6_remove_##name(IUISettings6 *iface,EventRegistrationToken token) \
{ return remove_ui_settings_event(&impl_from_IUISettings6(iface)->events,kind,token); }

UI_EVENT6(AnimationsEnabledChanged,6)
UI_EVENT6(MessageDurationChanged,7)
#undef UI_EVENT6

static const struct IUISettings6Vtbl uisettings6_vtbl={
    uisettings6_QueryInterface,uisettings6_AddRef,uisettings6_Release,
    uisettings6_GetIids,uisettings6_GetRuntimeClassName,uisettings6_GetTrustLevel,
    uisettings6_add_AnimationsEnabledChanged,uisettings6_remove_AnimationsEnabledChanged,
    uisettings6_add_MessageDurationChanged,uisettings6_remove_MessageDurationChanged
};
