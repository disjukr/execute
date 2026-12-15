/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Windows.UI.Core keyboard arguments. Keep all projections of an event on
 * one controlling IUnknown so handlers share the Handled flag. */
static const IID input_key_args_id={0x5ff5e930,0x2544,0x4a17,{0xbd,0x78,0x1f,0x2f,0xde,0xbb,0x10,0x6b}};
static const IID input_key_args2_id={0x583add98,0x0790,0x4571,{0x9b,0x12,0x64,0x5e,0xf9,0xd7,0x9e,0x42}};
static const IID input_character_args_id={0xc584659f,0x99b2,0x4bcc,{0xbd,0x33,0x04,0xe6,0x3f,0x42,0x90,0x2e}};
static const IID input_accelerator_args_id={0xff1c4c4a,0x9287,0x470b,{0x83,0x6e,0x90,0x86,0xe3,0x12,0x6a,0xde}};

struct input_key_status {
    UINT32 repeat,scan;
    BOOLEAN extended,menu,previous,released;
};
struct input_key_args {
    struct input_event_args event;
    composition_member device;
    UINT type,key;
    struct input_key_status status;
};
static HRESULT WINAPI input_key_code(composition_member *part,UINT *out)
{
    if (!out) return E_POINTER;
    *out=((struct input_key_args *)part->owner)->key;
    return S_OK;
}
static HRESULT WINAPI input_key_type(composition_member *part,UINT *out)
{
    if (!out) return E_POINTER;
    *out=((struct input_key_args *)part->owner)->type;
    return S_OK;
}
static HRESULT WINAPI input_key_status(composition_member *part,struct input_key_status *out)
{
    if (!out) return E_POINTER;
    *out=((struct input_key_args *)part->owner)->status;
    return S_OK;
}
static const void *const input_key_methods[]={COMPOSITION_VALUE_METHODS,input_key_code,input_key_status};
static const void *const input_accelerator_methods[]={COMPOSITION_VALUE_METHODS,input_key_type,input_key_code,input_key_status};
static HRESULT WINAPI input_key_device(composition_member *part,HSTRING *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return S_OK;
}
static const void *const input_device_methods[]={COMPOSITION_VALUE_METHODS,input_key_device};

static BOOL site_raise_key(struct site_input *keyboard,const MSG *msg,UINT event)
{
    if (!keyboard->listeners[event]) return FALSE;
    const BOOL accelerator=event==0,character=event==1;
    const WCHAR *name=accelerator ? L"Windows.UI.Core.AcceleratorKeyEventArgs" :
        character ? L"Windows.UI.Core.CharacterReceivedEventArgs" : L"Windows.UI.Core.KeyEventArgs";
    const IID *id=accelerator ? &input_accelerator_args_id : character ? &input_character_args_id : &input_key_args_id;
    struct input_key_args *args=composition_new(sizeof(*args),name,id,
        accelerator ? input_accelerator_methods : input_key_methods,NULL);
    if (!args) return FALSE;
    args->event.value.secondary=(composition_member){input_handled_methods,&args->event.value,&input_handled_id};
    if (id==&input_key_args_id) {
        args->device=(composition_member){input_device_methods,&args->event.value,&input_key_args2_id};
        args->event.value.extra=&args->device;
        args->event.value.extra_count=1;
    }
    args->key=(UINT)msg->wParam;
    args->type=msg->message==WM_UNICHAR ? 8 : msg->message-WM_KEYDOWN;
    DWORD bits=(DWORD)msg->lParam;
    args->status=(struct input_key_status){LOWORD(bits),(bits>>16)&255,(bits>>24)&1,(bits>>29)&1,(bits>>30)&1,bits>>31};

    site_invoke_handlers(keyboard,event,&args->event);
    BOOL handled=args->event.handled;
    value_drop(&args->event.value.primary);
    return handled;
}

static void site_deliver_key(struct site_input *keyboard,MSG *msg)
{
    if (site_raise_key(keyboard,msg,0)) {
        msg->message=WM_NULL;
        return;
    }
    switch (msg->message) {
    case WM_KEYDOWN: site_raise_key(keyboard,msg,2); break;
    case WM_KEYUP: site_raise_key(keyboard,msg,3); break;
    case WM_SYSKEYDOWN: site_raise_key(keyboard,msg,4); break;
    case WM_SYSKEYUP: site_raise_key(keyboard,msg,5); break;
    case WM_CHAR: case WM_SYSCHAR: case WM_UNICHAR: site_raise_key(keyboard,msg,1); break;
    }
}
