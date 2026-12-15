/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Windows.UI.Internal.Input.FocusObserver. The two events share the
 * FocusChangedEventArgs ABI. Ordinary HWND focus has no navigation direction. */
static HRESULT WINAPI input_focus_direction(composition_member *part,UINT *out)
{
    if (!out) return E_POINTER;
    *out=0;
    return S_OK;
}

static void site_deliver_focus(struct site_input *observer,BOOLEAN focused)
{
    static const IID id={0x48bd5b2e,0x85f0,0x5380,{0x84,0xa5,0x7a,0x3f,0x7b,0x9d,0x7e,0x62}};
    static const void *const methods[]={COMPOSITION_VALUE_METHODS,input_focus_direction};
    const UINT event=focused ? 0 : 1;
    if (observer->closed || (observer->focus_known && observer->focused==focused)) return;
    /* A listener may transfer focus again, detach the site or release the
     * observer. Commit the transition before entering the application. */
    observer->focus_known=TRUE;
    observer->focused=focused;
    if (!observer->listeners[event]) return;
    struct input_event_args *args=composition_new(sizeof(*args),
        L"Windows.UI.Internal.Input.FocusChangedEventArgs",&id,methods,NULL);
    if (!args) return;
    value_retain(&observer->value.primary);
    site_invoke_handlers(observer,event,args);
    value_drop(&observer->value.primary);
    value_drop(&args->value.primary);
}

static void site_got_focus(IInspectable *site)
{
    struct guest_input_site *owner=input_site_owner(site);
    for (UINT i=0;i<ARRAYSIZE(owner->objects);i++) {
        struct site_input *obj=owner->objects[i];
        if (obj && obj->value.primary.methods==focus_observer_methods) {
            site_deliver_focus(obj,TRUE);
            break;
        }
    }
}
