/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Hook the guest queue on the subscribing GUI thread. Each message is
 * delivered once when removed, before TranslateMessage and DispatchMessage. */
struct input_queue {
    HHOOK hook,focus_hook;
    UINT focus_sites;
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
static void input_focus_message(struct input_queue *queue,HWND hwnd,UINT message)
{
    if (message!=WM_SETFOCUS && message!=WM_KILLFOCUS) return;
    for (struct site_input *obj=queue->sites;obj;obj=obj->queue_next) {
        if (obj->value.primary.methods!=focus_observer_methods || site_window(obj)!=hwnd) continue;
        BOOLEAN focused;
        if (SUCCEEDED(site_has_focus(&obj->value.primary,&focused)) && focused==(message==WM_SETFOCUS))
            site_deliver_focus(obj,focused);
        break;
    }
}

/* SetFocus sends its notifications directly. Desktop activation can also
 * queue them for the thread which owns the window. */
static LRESULT CALLBACK input_focus_hook(INT code,WPARAM sent,LPARAM param)
{
    struct input_queue *queue=FlsGetValue(input_queue_slot);
    if (!queue) return 0;
    CWPSTRUCT *msg=(CWPSTRUCT *)param;
    if (code==HC_ACTION && msg && msg->hwnd) input_focus_message(queue,msg->hwnd,msg->message);
    return queue->next(NULL,code,sent,param);
}
static LRESULT CALLBACK input_queue_hook(INT code,WPARAM remove,LPARAM param)
{
    struct input_queue *queue=FlsGetValue(input_queue_slot);
    if (!queue) return 0;
    MSG *msg=(MSG *)param;
    if (code==HC_ACTION && remove==PM_REMOVE && msg && msg->hwnd) {
        const BOOL key=msg->message>=WM_KEYFIRST && msg->message<=WM_KEYLAST;
        const BOOL pointer=(msg->message>=WM_MOUSEFIRST && msg->message<=WM_MOUSELAST) || msg->message==WM_MOUSELEAVE;
        if (!key && !pointer) {
            if (queue->focus_sites) input_focus_message(queue,msg->hwnd,msg->message);
            return queue->next(NULL,code,remove,param);
        }
        for (struct site_input *obj=queue->sites;obj;obj=obj->queue_next) {
            if (obj->value.primary.methods!=(key ? keyboard_input_methods : pointer_observer_methods) ||
                site_window(obj)!=msg->hwnd) continue;
            value_retain(&obj->value.primary);
            if (key) site_deliver_key(obj,msg);
            else site_deliver_pointer(obj,msg);
            value_drop(&obj->value.primary);
            break;
        }
    }
    return queue->next(NULL,code,remove,param);
}
static void site_unwatch_input(struct site_input *obj)
{
    struct input_queue *queue=obj->queue;
    if (!queue) return;
    struct site_input **p=&queue->sites;
    while (*p && *p!=obj) p=&(*p)->queue_next;
    if (*p) *p=obj->queue_next;
    obj->queue=NULL;
    obj->queue_next=NULL;
    if (obj->value.primary.methods==focus_observer_methods && !--queue->focus_sites &&
        queue->unhook(queue->focus_hook)) queue->focus_hook=NULL;
    if (!queue->sites && queue->hook && queue->unhook(queue->hook)) queue->hook=NULL;
}
static HRESULT site_watch_input(struct site_input *obj)
{
    const BOOL focus=obj->value.primary.methods==focus_observer_methods;
    if (obj->queue || (!focus && obj->value.primary.methods!=keyboard_input_methods &&
        obj->value.primary.methods!=pointer_observer_methods)) return S_OK;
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
    if (!queue->hook || (focus && !queue->focus_hook)) {
        HMODULE user=GetModuleHandleW(L"user32.dll");
        HHOOK (WINAPI *install)(INT,HOOKPROC,HINSTANCE,DWORD)=(void *)GetProcAddress(user,"SetWindowsHookExW");
        queue->next=(void *)GetProcAddress(user,"CallNextHookEx");
        queue->unhook=(void *)GetProcAddress(user,"UnhookWindowsHookEx");
        if (!install || !queue->next || !queue->unhook) return E_NOTIMPL;
        if (!queue->hook) queue->hook=install(WH_GETMESSAGE,input_queue_hook,NULL,GetCurrentThreadId());
        if (!queue->hook) return HRESULT_FROM_WIN32(GetLastError());
        if (focus && !queue->focus_hook) {
            queue->focus_hook=install(WH_CALLWNDPROC,input_focus_hook,NULL,GetCurrentThreadId());
            if (!queue->focus_hook) {
                HRESULT hr=HRESULT_FROM_WIN32(GetLastError());
                if (!queue->sites && queue->unhook(queue->hook)) queue->hook=NULL;
                return hr;
            }
        }
    }
    if (focus) queue->focus_sites++;
    obj->queue=queue;
    obj->queue_next=queue->sites;
    queue->sites=obj;
    return S_OK;
}
