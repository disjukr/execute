/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Windows.UI.Core keyboard arguments. Keep all projections of an event on
 * one controlling IUnknown so handlers share the Handled flag. */
static const IID input_key_args_id={0x5ff5e930,0x2544,0x4a17,{0xbd,0x78,0x1f,0x2f,0xde,0xbb,0x10,0x6b}};
static const IID input_key_args2_id={0x583add98,0x0790,0x4571,{0x9b,0x12,0x64,0x5e,0xf9,0xd7,0x9e,0x42}};
static const IID input_character_args_id={0xc584659f,0x99b2,0x4bcc,{0xbd,0x33,0x04,0xe6,0x3f,0x42,0x90,0x2e}};
static const IID input_accelerator_args_id={0xff1c4c4a,0x9287,0x470b,{0x83,0x6e,0x90,0x86,0xe3,0x12,0x6a,0xde}};
static const IID input_handled_id={0x272b1ef3,0xc633,0x4da5,{0xa2,0x6c,0xc6,0xd0,0xf5,0x6b,0x29,0xda}};

struct input_key_status {
    UINT32 repeat,scan;
    BOOLEAN extended,menu,previous,released;
};
struct input_key_args {
    composition_value value;
    composition_member device;
    UINT type,key;
    struct input_key_status status;
    BOOLEAN handled;
};
static HRESULT WINAPI input_get_handled(composition_member *part,BOOLEAN *out)
{
    if (!out) return E_POINTER;
    *out=((struct input_key_args *)part->owner)->handled;
    return S_OK;
}
static HRESULT WINAPI input_set_handled(composition_member *part,BOOLEAN handled)
{
    ((struct input_key_args *)part->owner)->handled=!!handled;
    return S_OK;
}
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
static const void *const input_handled_methods[]={COMPOSITION_VALUE_METHODS,input_get_handled,input_set_handled};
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
    UINT count=0;
    for (struct batch_listener *it=keyboard->listeners[event];it;it=it->next) count++;
    if (!count) return FALSE;
    const BOOL accelerator=event==0,character=event==1;
    const WCHAR *name=accelerator ? L"Windows.UI.Core.AcceleratorKeyEventArgs" :
        character ? L"Windows.UI.Core.CharacterReceivedEventArgs" : L"Windows.UI.Core.KeyEventArgs";
    const IID *id=accelerator ? &input_accelerator_args_id : character ? &input_character_args_id : &input_key_args_id;
    struct input_key_args *args=composition_new(sizeof(*args),name,id,
        accelerator ? input_accelerator_methods : input_key_methods,NULL);
    if (!args) return FALSE;
    args->value.secondary=(composition_member){input_handled_methods,&args->value,&input_handled_id};
    if (id==&input_key_args_id) {
        args->device=(composition_member){input_device_methods,&args->value,&input_key_args2_id};
        args->value.extra=&args->device;
        args->value.extra_count=1;
    }
    args->key=(UINT)msg->wParam;
    args->type=msg->message==WM_UNICHAR ? 8 : msg->message-WM_KEYDOWN;
    DWORD bits=(DWORD)msg->lParam;
    args->status=(struct input_key_status){LOWORD(bits),(bits>>16)&255,(bits>>24)&1,(bits>>29)&1,(bits>>30)&1,bits>>31};

    /* Dispatch from a snapshot in registration order. Handlers can close the
     * site, unsubscribe or start a nested pump while processing the event. */
    IUnknown *local[4],**handlers=count<=ARRAYSIZE(local) ? local : HeapAlloc(GetProcessHeap(),0,count*sizeof(*handlers));
    if (handlers) {
        UINT n=count;
        for (struct batch_listener *it=keyboard->listeners[event];it;it=it->next) {
            handlers[--n]=it->handler;
            IUnknown_AddRef(it->handler);
        }
        typedef HRESULT (WINAPI *invoke)(IUnknown *,IInspectable *,IInspectable *);
        for (UINT i=0;i<count;i++) {
            IUnknown *handler=handlers[i];
            if (!keyboard->closed) ((invoke *)handler->lpVtbl)[3](handler,(IInspectable *)keyboard,(IInspectable *)args);
            IUnknown_Release(handler);
        }
        if (handlers!=local) HeapFree(GetProcessHeap(),0,handlers);
    }
    BOOL handled=args->handled;
    value_drop(&args->value.primary);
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

/* Hook the guest queue on the subscribing GUI thread. Each message is
 * delivered once when removed, before TranslateMessage and DispatchMessage. */
struct input_queue {
    HHOOK hook;
    struct site_input *sites;
    LRESULT (WINAPI *next)(HHOOK,INT,WPARAM,LPARAM);
    BOOL (WINAPI *unhook)(HHOOK);
};
static LONG input_queue_slot=-1;
static void CALLBACK input_queue_free(void *data)
{
    struct input_queue *queue=data;
    while (queue->sites) {
        struct site_input *obj=queue->sites;
        queue->sites=obj->queue_next;
        obj->queue=NULL;
        obj->queue_next=NULL;
    }
    string_free(queue);
}
static LRESULT CALLBACK input_queue_hook(INT code,WPARAM remove,LPARAM param)
{
    struct input_queue *queue=FlsGetValue(input_queue_slot);
    if (!queue) return 0;
    MSG *msg=(MSG *)param;
    if (code==HC_ACTION && remove==PM_REMOVE && msg && msg->hwnd &&
        msg->message>=WM_KEYFIRST && msg->message<=WM_KEYLAST) {
        for (struct site_input *obj=queue->sites;obj;obj=obj->queue_next) {
            if (site_window(obj)!=msg->hwnd) continue;
            value_retain(&obj->value.primary);
            site_deliver_key(obj,msg);
            value_drop(&obj->value.primary);
            break;
        }
    }
    return queue->next(NULL,code,remove,param);
}
static void site_unwatch_keyboard(struct site_input *obj)
{
    struct input_queue *queue=obj->queue;
    if (!queue) return;
    struct site_input **p=&queue->sites;
    while (*p && *p!=obj) p=&(*p)->queue_next;
    if (*p) *p=obj->queue_next;
    obj->queue=NULL;
    obj->queue_next=NULL;
    if (!queue->sites && queue->hook && queue->unhook(queue->hook)) queue->hook=NULL;
}
static HRESULT site_watch_keyboard(struct site_input *obj)
{
    if (obj->queue || obj->value.primary.methods!=keyboard_input_methods) return S_OK;
    LONG slot=InterlockedCompareExchange(&input_queue_slot,0,0);
    if (slot==-1) {
        const DWORD n=FlsAlloc(input_queue_free);
        if (n==FLS_OUT_OF_INDEXES) return E_OUTOFMEMORY;
        slot=InterlockedCompareExchange(&input_queue_slot,n,-1);
        if (slot==-1) slot=n;
        else FlsFree(n);
    }
    struct input_queue *queue=FlsGetValue(slot);
    if (!queue) {
        queue=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*queue));
        if (!queue) return E_OUTOFMEMORY;
        if (!FlsSetValue(slot,queue)) {
            string_free(queue);
            return E_OUTOFMEMORY;
        }
    }
    if (!queue->hook) {
        HMODULE user=GetModuleHandleW(L"user32.dll");
        HHOOK (WINAPI *install)(INT,HOOKPROC,HINSTANCE,DWORD)=(void *)GetProcAddress(user,"SetWindowsHookExW");
        queue->next=(void *)GetProcAddress(user,"CallNextHookEx");
        queue->unhook=(void *)GetProcAddress(user,"UnhookWindowsHookEx");
        if (!install || !queue->next || !queue->unhook) return E_NOTIMPL;
        queue->hook=install(WH_GETMESSAGE,input_queue_hook,NULL,GetCurrentThreadId());
        if (!queue->hook) return HRESULT_FROM_WIN32(GetLastError());
    }
    obj->queue=queue;
    obj->queue_next=queue->sites;
    queue->sites=obj;
    return S_OK;
}
