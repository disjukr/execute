/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Input objects for desktop XAML. Keep the same lifetime and identity for
 * repeated requests for the same input site. */
struct site_input {
    composition_value value;
    composition_member manipulation;
    struct site_input **slot,*queue_next;
    struct input_queue *queue;
    IInspectable *site,*context,*point_factory,*last_point;
    BOOL (WINAPI *pointer_info)(UINT32,POINTER_INFO *);
    BOOL (WINAPI *track_mouse)(TRACKMOUSEEVENT *);
    UINT32 last_frame;
    GUID type;
    UINT64 id;
    struct batch_listener *listeners[12];
    INT64 token;
    BOOLEAN closed,focus_known,focused;
};

static HRESULT site_watch_input(struct site_input *);
static void site_unwatch_input(struct site_input *);
static HRESULT WINAPI site_input_close(composition_member *part)
{
    struct site_input *obj=(void *)part->owner;
    if (obj->closed) return S_OK;
    obj->closed=TRUE;
    site_unwatch_input(obj);
    if (obj->slot) *obj->slot=NULL;
    for (UINT i=0;i<ARRAYSIZE(obj->listeners);i++) {
        struct batch_listener *item;
        while ((item=obj->listeners[i])) {
            obj->listeners[i]=item->next;
            IUnknown_Release(item->handler);
            string_free(item);
        }
    }
    if (obj->last_point) IInspectable_Release(obj->last_point);
    if (obj->point_factory) IInspectable_Release(obj->point_factory);
    if (obj->context) IInspectable_Release(obj->context);
    if (obj->site) IInspectable_Release(obj->site);
    return S_OK;
}
static void site_input_destroy(composition_value *obj)
{ site_input_close(&obj->primary); }
static const void *const site_input_close_methods[]={COMPOSITION_VALUE_METHODS,site_input_close};
static HRESULT site_input_for(IInspectable *site,IInspectable **out,struct site_input **slot,
                              const WCHAR *name,REFIID id,const void *const *methods)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!slot) return E_INVALIDARG;
    if (*slot) value_retain(&(*slot)->value.primary);
    else {
        struct site_input *obj=composition_new(sizeof(*obj),name,id,methods,site_input_destroy);
        if (!obj) return E_OUTOFMEMORY;
        obj->value.secondary=(composition_member){site_input_close_methods,&obj->value,&compositor_close_iid};
        IInspectable_AddRef(site);
        obj->site=site;
        obj->slot=slot;
        *slot=obj;
    }
    *out=(IInspectable *)*slot;
    return S_OK;
}
static HRESULT site_listen(composition_member *part,IUnknown *handler,INT64 *token,UINT event)
{
    struct site_input *obj=(void *)part->owner;
    if (!token) return E_POINTER;
    if (!handler || event>=ARRAYSIZE(obj->listeners)) return E_INVALIDARG;
    if (obj->closed) return RO_E_CLOSED;
    HRESULT hr=site_watch_input(obj);
    if (FAILED(hr)) return hr;
    struct batch_listener *item=HeapAlloc(GetProcessHeap(),0,sizeof(*item));
    if (!item) return E_OUTOFMEMORY;
    IUnknown_AddRef(handler);
    *item=(struct batch_listener){obj->listeners[event],handler,++obj->token};
    obj->listeners[event]=item;
    *token=item->token;
    return S_OK;
}
static HRESULT site_forget(composition_member *part,INT64 token,UINT event)
{
    struct site_input *obj=(void *)part->owner;
    if (event>=ARRAYSIZE(obj->listeners)) return E_INVALIDARG;
    struct batch_listener **place=&obj->listeners[event];
    while (*place && (*place)->token!=token) place=&(*place)->next;
    if (*place) {
        struct batch_listener *item=*place;
        *place=item->next;
        IUnknown_Release(item->handler);
        string_free(item);
    }
    return S_OK;
}
#define SITE_EVENT(idx) \
static HRESULT WINAPI site_add_##idx(composition_member *p,IUnknown *h,INT64 *t) \
{ return site_listen(p,h,t,idx); } \
static HRESULT WINAPI site_remove_##idx(composition_member *p,INT64 t) \
{ return site_forget(p,t,idx); }
SITE_EVENT(0) SITE_EVENT(1) SITE_EVENT(2) SITE_EVENT(3) SITE_EVENT(4) SITE_EVENT(5) SITE_EVENT(6)
SITE_EVENT(7) SITE_EVENT(8) SITE_EVENT(9) SITE_EVENT(10)
#undef SITE_EVENT
#define SITE_PAIR(idx) site_add_##idx,site_remove_##idx
static HRESULT keyboard_state(composition_member *part,UINT key,UINT *out,BOOL async)
{
    if (!out) return E_POINTER;
    *out=0;
    if (((struct site_input *)part->owner)->closed) return RO_E_CLOSED;
    if (key>=256) return E_INVALIDARG;
    unsigned state=GuiRequest(NULL,GUI_KEYBOARD_STATE,(async ? GUEST_ASYNC_KEYBOARD_BASE : 1)+key,NULL);
    if (state>255) return HRESULT_FROM_NT(state);
    *out=((state&0x80)>>7)|((state&1)<<1);
    return S_OK;
}
static HRESULT WINAPI keyboard_get(composition_member *part,UINT key,UINT *out)
{ return keyboard_state(part,key,out,FALSE); }
static HRESULT WINAPI keyboard_current(composition_member *part,UINT key,UINT *out)
{ return keyboard_state(part,key,out,TRUE); }
static HRESULT WINAPI keyboard_device(composition_member *part,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return ((struct site_input *)part->owner)->closed ? RO_E_CLOSED : S_OK;
}
static const void *const keyboard_input_methods[]={COMPOSITION_VALUE_METHODS,
    keyboard_get,keyboard_current,keyboard_device,SITE_PAIR(0),SITE_PAIR(1),SITE_PAIR(2),SITE_PAIR(3),
    SITE_PAIR(4),SITE_PAIR(5),SITE_PAIR(6)};
static HWND site_window(struct site_input *obj)
{
    return input_site_window(obj->site);
}
static HRESULT WINAPI site_has_focus(composition_member *part,BOOLEAN *out)
{
    struct site_input *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    if (obj->closed) return RO_E_CLOSED;
    unsigned reply[4];
    HWND hwnd=site_window(obj);
    *out=hwnd && GuiRequest(NULL,GUI_GET_FOCUS,0,reply) && (UINT_PTR)hwnd==reply[0];
    return S_OK;
}
static void site_got_focus(IInspectable *site);
static HRESULT WINAPI site_set_focus(composition_member *part,BOOLEAN *out)
{
    struct site_input *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    if (obj->closed) return RO_E_CLOSED;
    HWND hwnd=site_window(obj);
    HWND (WINAPI *focus)(HWND)=(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"SetFocus");
    if (hwnd && focus) focus(hwnd);
    HRESULT hr=site_has_focus(part,out);
    /* A desktop island can attach to an HWND which already owns focus.
     * SetFocus then succeeds without sending another WM_SETFOCUS. */
    if (SUCCEEDED(hr) && *out) site_got_focus(obj->site);
    return hr;
}
static HRESULT WINAPI site_activation(composition_member *part,UINT *out)
{
    if (!out) return E_POINTER;
    BOOLEAN focused;
    HRESULT hr=site_has_focus(part,&focused);
    if (SUCCEEDED(hr)) *out=focused;
    return hr;
}
static HRESULT WINAPI site_has_capture(composition_member *part,BOOLEAN *out)
{
    struct site_input *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    if (obj->closed) return RO_E_CLOSED;
    unsigned reply[4];
    HWND hwnd=site_window(obj);
    *out=hwnd && GuiRequest(NULL,GUI_POINTER_CAPTURE,1,reply) && !reply[0] && reply[1]==(UINT_PTR)hwnd;
    return S_OK;
}
static HRESULT WINAPI site_capture(composition_member *part,BOOLEAN *out)
{
    struct site_input *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    if (obj->closed) return RO_E_CLOSED;
    HWND hwnd=site_window(obj);
    HWND (WINAPI *capture)(HWND)=(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"SetCapture");
    if (hwnd && capture) capture(hwnd);
    return site_has_capture(part,out);
}
static HRESULT WINAPI site_release_capture(composition_member *part,BOOLEAN *out)
{
    HRESULT hr=site_has_capture(part,out);
    if (FAILED(hr) || !*out) return hr;
    BOOL (WINAPI *release)(void)=(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"ReleaseCapture");
    *out=release && release();
    return S_OK;
}
static HRESULT WINAPI site_cursor_position(composition_member *part,composition_point *out)
{
    struct site_input *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    if (obj->closed) return RO_E_CLOSED;
    unsigned reply[4];
    if (!GuiRequest(NULL,GUI_CURSOR_POSITION,0,reply)) return E_FAIL;
    POINT p={(LONG)reply[0],(LONG)reply[1]};
    HWND hwnd=site_window(obj);
    BOOL (WINAPI *convert)(HWND,POINT *)=(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),"ScreenToClient");
    if (hwnd && convert) convert(hwnd,&p);
    *out=(composition_point){p.x,p.y};
    return S_OK;
}
static HRESULT WINAPI site_get_context(composition_member *part,IInspectable **out)
{
    struct site_input *obj=(void *)part->owner;
    if (!out) return E_POINTER;
    if (obj->closed) return RO_E_CLOSED;
    if ((*out=obj->context)) IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI site_set_context(composition_member *part,IInspectable *value)
{
    struct site_input *obj=(void *)part->owner;
    if (obj->closed) return RO_E_CLOSED;
    if (value) IInspectable_AddRef(value);
    IInspectable *old=obj->context;
    obj->context=value;
    if (old) IInspectable_Release(old);
    return S_OK;
}
#define INPUT_PROPERTY(field,type_name) \
static HRESULT WINAPI site_get_##field(composition_member *part,type_name *out) \
{ \
    struct site_input *obj=(void *)part->owner; \
    if (!out) return E_POINTER; \
    if (obj->closed) return RO_E_CLOSED; \
    *out=obj->field; \
    return S_OK; \
} \
static HRESULT WINAPI site_set_##field(composition_member *part,type_name value) \
{ \
    struct site_input *obj=(void *)part->owner; \
    if (obj->closed) return RO_E_CLOSED; \
    obj->field=value; \
    return S_OK; \
}
INPUT_PROPERTY(id,UINT64)
INPUT_PROPERTY(type,GUID)
#undef INPUT_PROPERTY
static const void *const focus_control_methods[]={COMPOSITION_VALUE_METHODS,site_set_focus,site_has_focus};
static const void *const pointer_cursor_methods[]={COMPOSITION_VALUE_METHODS,site_cursor_position,site_get_context,site_set_context};
static const void *const mouse_capture_methods[]={COMPOSITION_VALUE_METHODS,site_capture,site_release_capture,site_has_capture};
static const void *const touch_hit_methods[]={COMPOSITION_VALUE_METHODS,SITE_PAIR(0)};
static const void *const focus_observer_methods[]={COMPOSITION_VALUE_METHODS,site_has_focus,SITE_PAIR(0),SITE_PAIR(1)};
static const void *const pointer_observer_methods[]={COMPOSITION_VALUE_METHODS,SITE_PAIR(0),SITE_PAIR(1),
    SITE_PAIR(2),SITE_PAIR(3),SITE_PAIR(4),SITE_PAIR(5),SITE_PAIR(6),SITE_PAIR(7),SITE_PAIR(8),SITE_PAIR(9)};
static const void *const input_drop_methods[]={COMPOSITION_VALUE_METHODS,site_get_id,site_set_id,site_get_type,site_set_type,
    site_get_context,site_set_context};
static const void *const input_activation_methods[]={COMPOSITION_VALUE_METHODS,site_activation,SITE_PAIR(0)};
static const IID input_handled_id={0x272b1ef3,0xc633,0x4da5,{0xa2,0x6c,0xc6,0xd0,0xf5,0x6b,0x29,0xda}};

struct input_event_args {
    composition_value value;
    BOOLEAN handled;
};
static HRESULT WINAPI input_get_handled(composition_member *part,BOOLEAN *out)
{
    if (!out) return E_POINTER;
    *out=((struct input_event_args *)part->owner)->handled;
    return S_OK;
}
static HRESULT WINAPI input_set_handled(composition_member *part,BOOLEAN handled)
{
    ((struct input_event_args *)part->owner)->handled=!!handled;
    return S_OK;
}
static const void *const input_handled_methods[]={COMPOSITION_VALUE_METHODS,input_get_handled,input_set_handled};

static void site_invoke_handlers(struct site_input *input,UINT event,struct input_event_args *args)
{
    UINT count=0;
    for (struct batch_listener *it=input->listeners[event];it;it=it->next) count++;
    if (!count) return;
    /* Dispatch from a snapshot in registration order. Handlers can close the
     * site, unsubscribe or start a nested pump while processing the event. */
    IUnknown *local[4],**handlers=count<=ARRAYSIZE(local) ? local : HeapAlloc(GetProcessHeap(),0,count*sizeof(*handlers));
    if (handlers) {
        UINT n=count;
        for (struct batch_listener *it=input->listeners[event];it;it=it->next) {
            handlers[--n]=it->handler;
            IUnknown_AddRef(it->handler);
        }
        typedef HRESULT (WINAPI *invoke)(IUnknown *,IInspectable *,IInspectable *);
        for (UINT i=0;i<count;i++) {
            IUnknown *handler=handlers[i];
            if (!input->closed) ((invoke *)handler->lpVtbl)[3](handler,(IInspectable *)input,(IInspectable *)args);
            IUnknown_Release(handler);
        }
        if (handlers!=local) HeapFree(GetProcessHeap(),0,handlers);
    }
}

#include "input-keyboard.h"
#include "input-pointer.h"
#include "input-focus.h"
#include "input-queue.h"

static const IID direct_manipulation_id={0x4672ca0b,0x43ba,0x591d,{0xab,0xd0,0x38,0x06,0x27,0x8c,0x58,0x45}};
static const void *const direct_manipulation_methods[]={COMPOSITION_VALUE_METHODS,SITE_PAIR(10)};
#undef SITE_PAIR
static const struct site_input_type {
    const WCHAR *name;
    IID statics,id;
    const void *const *methods;
} input_types[]={
    {L"Windows.UI.Internal.Input.KeyboardInput",
        {0xc08f828b,0x7c5a,0x5547,{0xad,0xa4,0x1e,0xb3,0xa3,0x61,0x5d,0xb7}},
        {0xcdaa6b9a,0x3990,0x5c1e,{0x91,0x6f,0x7e,0x81,0x2a,0xa2,0x33,0x35}},keyboard_input_methods},
    {L"Windows.UI.Internal.Input.FocusController",
        {0x9c5e8eac,0xded4,0x5dc8,{0x9c,0x9f,0x05,0x07,0x85,0x90,0x59,0xe5}},
        {0xae7b1e90,0x62bf,0x5698,{0xb0,0xe7,0x13,0x8f,0x0f,0x5d,0x8b,0xfd}},focus_control_methods},
    {L"Windows.UI.Internal.Input.PointerCursorController",
        {0x2c4e42d1,0x884c,0x568f,{0x97,0xa8,0x13,0x6e,0xd4,0xa6,0xc8,0xbf}},
        {0x2bbe918f,0x0b13,0x503c,{0x98,0x29,0xed,0xa2,0xa8,0x3b,0x80,0x72}},pointer_cursor_methods},
    {L"Windows.UI.Internal.Input.MouseCapture",
        {0x534a7e27,0xab7f,0x54fc,{0xac,0xc9,0x69,0x66,0x11,0x89,0x53,0x2d}},
        {0xff810b24,0x61e3,0x5af4,{0xa2,0x90,0x05,0x93,0xd9,0x7b,0xd6,0x37}},mouse_capture_methods},
    {L"Windows.UI.Internal.Input.TouchHitTestingProvider",
        {0xbefb3fc2,0x038e,0x527f,{0x91,0xef,0xf5,0x1f,0x30,0x14,0x76,0xa3}},
        {0x6aa11fa8,0xceb6,0x5e3b,{0xa0,0xa3,0x9c,0x06,0x58,0x39,0xde,0x4e}},touch_hit_methods},
    {L"Windows.UI.Internal.Input.FocusObserver",
        {0xdd39f63d,0x4687,0x589b,{0xac,0xd7,0x3f,0xf1,0x2b,0x2d,0x96,0x70}},
        {0x2be278b2,0x1fc0,0x54de,{0x8b,0x40,0xc1,0x48,0x0e,0x09,0x4d,0x2b}},focus_observer_methods},
    {L"Windows.UI.Internal.Input.PointerInputObserver",
        {0xfc7b9d72,0x1c95,0x55ce,{0x87,0x14,0x1f,0x3a,0x4b,0x85,0x62,0xe3}},
        {0xdb9bcab2,0xabc9,0x5b11,{0x88,0xab,0xab,0x4b,0x00,0x3d,0xd6,0x04}},pointer_observer_methods},
    {L"Windows.UI.Internal.Input.InputDropTarget",
        {0xcee3cc82,0x6632,0x5b76,{0x97,0xef,0xd3,0x30,0x79,0x92,0x6f,0xff}},
        {0xf3889178,0x1f72,0x4379,{0xbf,0x87,0x91,0xa7,0xdf,0xac,0x9f,0x78}},input_drop_methods},
    {L"Windows.UI.Internal.Input.InputActivationListenerPartner",
        {0x7bf4c50d,0x3308,0x5220,{0xa9,0xf7,0x25,0xb3,0xda,0x1a,0x9a,0xab}},
        {0x5d6d4ed2,0x28c7,0x5ae3,{0xaa,0x74,0xc9,0x18,0xa9,0xf2,0x43,0xca}},input_activation_methods},
};
_Static_assert(ARRAYSIZE(input_types)==ARRAYSIZE(((struct guest_input_site *)0)->objects),"input slot count");
static HRESULT WINAPI site_get_object(composition_member *part,IInspectable *site,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!site || site->lpVtbl!=&input_site_vt) return E_INVALIDARG;
    for (UINT i=0;i<ARRAYSIZE(input_types);i++) {
        const struct site_input_type *type=&input_types[i];
        if (part->id!=&type->statics) continue;
        struct site_input **slot=&input_site_owner(site)->objects[i];
        HRESULT hr=site_input_for(site,out,slot,type->name,&type->id,type->methods);
        if (SUCCEEDED(hr) && type->methods==pointer_observer_methods) {
            struct site_input *obj=*slot;
            obj->manipulation=(composition_member){direct_manipulation_methods,&obj->value,&direct_manipulation_id};
            obj->value.extra=&obj->manipulation;
            obj->value.extra_count=1;
        }
        return hr;
    }
    return E_NOINTERFACE;
}
static const void *const site_input_statics_methods[]={COMPOSITION_VALUE_METHODS,site_get_object};

/* The desktop manager is keyed by the HWND of the supplied InputDropTarget.
 * Reuse Wine's manager and the same destruction callback as the HWND API. */
static const IID island_dragdrop_id={0xacbedab7,0xe1fa,0x4fd6,{0xa9,0x9e,0x88,0xbf,0x0b,0x0b,0xe7,0xfa}};
static HRESULT WINAPI island_drop_manager(composition_member *part,composition_member *target,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!target || target->methods!=input_drop_methods) return E_INVALIDARG;
    struct site_input *obj=(void *)target->owner;
    if (obj->closed) return RO_E_CLOSED;
    return create_core_dragdrop_manager(site_window(obj),&IID_ICoreDragDropManager,out);
}
static const void *const island_dragdrop_methods[]={COMPOSITION_VALUE_METHODS,island_drop_manager};
