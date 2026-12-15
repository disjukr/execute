/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Windows.UI.Core.PointerEventArgs for desktop XAML input sites. */
static const IID input_pointer_args_id={0x920d9cb1,0xa5fc,0x4a21,{0x8c,0x09,0x49,0xdf,0xe6,0xff,0xe2,0x5f}};
static const IID input_point_statics_id={0xa506638d,0x2a1a,0x413e,{0xbc,0x75,0x9f,0x38,0x38,0x1c,0xc0,0x69}};

struct input_pointer_args {
    struct input_event_args event;
    IInspectable *point;
    UINT modifiers;
};
static void input_pointer_destroy(composition_value *value)
{
    struct input_pointer_args *args=(void *)value;
    if (args->point) IInspectable_Release(args->point);
}
static HRESULT WINAPI input_pointer_point(composition_member *part,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=((struct input_pointer_args *)part->owner)->point;
    IInspectable_AddRef(*out);
    return S_OK;
}
static HRESULT WINAPI input_pointer_keys(composition_member *part,UINT *out)
{
    if (!out) return E_POINTER;
    *out=((struct input_pointer_args *)part->owner)->modifiers;
    return S_OK;
}
static HRESULT WINAPI input_pointer_intermediate(composition_member *part,IInspectable **out)
{
    if (!out) return E_POINTER;
    static const IID id={0xdfa655cf,0xfde7,0x5048,{0xb4,0xbf,0xc9,0x09,0x23,0x1b,0x7e,0xdb}};
    HRESULT hr=create_composition_vector(&id,L"Windows.Foundation.Collections.IVector`1<Windows.UI.Input.PointerPoint>",out);
    if (FAILED(hr)) return hr;
    hr=vector_append((composition_member *)*out,((struct input_pointer_args *)part->owner)->point);
    if (FAILED(hr)) { IInspectable_Release(*out); *out=NULL; }
    return hr;
}
static const void *const input_pointer_methods[]={COMPOSITION_VALUE_METHODS,
    input_pointer_point,input_pointer_keys,input_pointer_intermediate};

/* The observer exposes paired add/remove methods in this order. */
enum pointer_event {
    INPUT_CAPTURE_LOST, INPUT_ENTERED, INPUT_EXITED, INPUT_MOVED, INPUT_PRESSED, INPUT_RELEASED,
    INPUT_ROUTED_AWAY, INPUT_ROUTED_RELEASED, INPUT_ROUTED_TO, INPUT_WHEEL
};

static void site_raise_pointer(struct site_input *obj,UINT event,IInspectable *point,UINT modifiers)
{
    if (obj->closed || !obj->listeners[event]) return;
    struct input_pointer_args *args=composition_new(sizeof(*args),L"Windows.UI.Core.PointerEventArgs",
        &input_pointer_args_id,input_pointer_methods,input_pointer_destroy);
    if (!args) return;
    composition_value *value=&args->event.value;
    value->secondary=(composition_member){input_handled_methods,value,&input_handled_id};
    IInspectable_AddRef(point);
    args->point=point;
    args->modifiers=modifiers;
    site_invoke_handlers(obj,event,&args->event);
    value_drop(&value->primary);
}

static BOOL site_open_pointer(struct site_input *obj)
{
    if (obj->point_factory) return TRUE;
    HMODULE user=GetModuleHandleW(L"user32.dll");
    obj->pointer_info=(void *)GetProcAddress(user,"GetPointerInfo");
    obj->track_mouse=(void *)GetProcAddress(user,"TrackMouseEvent");
    if (!obj->pointer_info || !obj->track_mouse) return FALSE;
    static const WCHAR name[]=L"Windows.UI.Input.PointerPoint";
    HSTRING classid;
    if (FAILED(WindowsCreateString(name,ARRAYSIZE(name)-1,&classid))) return FALSE;
    IInspectable *factory=NULL;
    HRESULT hr=RoGetActivationFactory(classid,&input_point_statics_id,(void **)&factory);
    WindowsDeleteString(classid);
    if (FAILED(hr) || !factory) return FALSE;
    if (obj->closed || obj->point_factory) IInspectable_Release(factory);
    else obj->point_factory=factory;
    return !obj->closed;
}

static void site_deliver_pointer(struct site_input *obj,const MSG *msg)
{
    UINT event;
    switch (msg->message) {
    case WM_MOUSEMOVE: event=INPUT_MOVED; break;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN:
        event=INPUT_PRESSED; break;
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP: case WM_XBUTTONUP:
        event=INPUT_RELEASED; break;
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: event=INPUT_WHEEL; break;
    case WM_MOUSELEAVE: {
        IInspectable *previous=obj->last_point;
        if (previous) {
            obj->last_point=NULL;
            site_raise_pointer(obj,INPUT_EXITED,previous,0);
            IInspectable_Release(previous);
        }
        return;
    }
    default: return;
    }
    /* USER32 publishes a single promoted mouse sample before WH_GETMESSAGE.
     * Only the matching removed message can deliver it. Obtain the WinRT
     * position, properties and device from Windows.UI in the guest. */
    POINTER_INFO info;
    if (!site_open_pointer(obj) || !obj->pointer_info(1,&info) ||
        info.hwndTarget!=msg->hwnd || info.dwTime!=msg->time || info.frameId==obj->last_frame) return;
    obj->last_frame=info.frameId;
    IInspectable *point=NULL,*factory=obj->point_factory;
    typedef HRESULT (WINAPI *get)(IInspectable *,UINT32,IInspectable **);
    IInspectable_AddRef(factory);
    HRESULT hr=((get *)factory->lpVtbl)[6](factory,info.pointerId,&point);
    IInspectable_Release(factory);
    if (FAILED(hr) || !point) return;
    if (!obj->closed) {
        UINT modifiers=((msg->wParam&MK_CONTROL) ? 1 : 0)|((msg->wParam&MK_SHIFT) ? 4 : 0);
        IInspectable *previous=obj->last_point;
        obj->last_point=point;
        IInspectable_AddRef(point);
        if (previous) IInspectable_Release(previous);
        else {
            TRACKMOUSEEVENT track={sizeof(track),TME_LEAVE,msg->hwnd};
            obj->track_mouse(&track);
            site_raise_pointer(obj,INPUT_ENTERED,point,modifiers);
        }
        site_raise_pointer(obj,event,point,modifiers);
    }
    IInspectable_Release(point);
}
