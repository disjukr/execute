/* COM contexts and message filters for guest apartments. */
#include <ctxtcall.h>

static const IID context_unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID context_threading_id={0x1ce,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID context_callback_id={0x1da,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static volatile LONG next_apartment_id=1;
static volatile LONG context_slot=FLS_OUT_OF_INDEXES;

struct apartment_registration {
    IApartmentShutdown *callback;
    struct apartment_registration *next;
};
struct guest_com_context {
    IComThreadingInfo threading;
    struct apartment_registration *registrations;
    IContextCallback callback;
    IMessageFilter *filter;
    IUnknown *call_state;
    IUnknown *dispatcher;
    GUID logical_thread;
    LONG refs;
    DWORD owner;
    HWND window;
    UINT64 apartment_id;
    volatile LONG active;
    BOOL has_logical_thread;
    UINT ole_refs;
    struct tlsdata { ULONG cancelcount; } calls;
};
static const IComThreadingInfoVtbl context_threading_vtbl;
static const IContextCallbackVtbl context_callback_vtbl;
static void WINAPI release_guest_context(void *);
static DWORD context_get_slot(BOOL create)
{
    DWORD slot=InterlockedCompareExchange(&context_slot,FLS_OUT_OF_INDEXES,FLS_OUT_OF_INDEXES);
    if (slot==FLS_OUT_OF_INDEXES && create) {
        DWORD candidate=FlsAlloc(release_guest_context);
        if (candidate==FLS_OUT_OF_INDEXES) return candidate;
        slot=InterlockedCompareExchange(&context_slot,candidate,FLS_OUT_OF_INDEXES);
        if (slot==FLS_OUT_OF_INDEXES) return candidate;
        FlsFree(candidate);
    }
    return slot;
}

static ULONG context_release(struct guest_com_context *object)
{
    ULONG refs=InterlockedDecrement(&object->refs);
    if (!refs) HeapFree(GetProcessHeap(),0,object);
    return refs;
}

static void WINAPI release_guest_context(void *value)
{
    struct guest_com_context *object=value;
    if (object) {
        InterlockedExchange(&object->active,FALSE);
        if (object->window) {
            HMODULE user=GetModuleHandleW(L"user32.dll");
            BOOL (WINAPI *destroy)(HWND)=user ? (void *)GetProcAddress(user,"DestroyWindow") : NULL;
            if (destroy) destroy(object->window);
        }
        while (object->registrations) {
            struct apartment_registration *entry=object->registrations;
            object->registrations=entry->next;
            IApartmentShutdown_OnUninitialize(entry->callback,object->apartment_id);
            IApartmentShutdown_Release(entry->callback);
            HeapFree(GetProcessHeap(),0,entry);
        }
        if (object->filter) {
            IMessageFilter *filter=object->filter;
            object->filter=NULL;
            IMessageFilter_Release(filter);
        }
        if (object->dispatcher) {
            IUnknown *dispatcher=object->dispatcher;
            object->dispatcher=NULL;
            IUnknown_Release(dispatcher);
        }
        context_release(object);
    }
}

static void clear_guest_context(void)
{
    DWORD slot=context_get_slot(FALSE);
    if (slot==FLS_OUT_OF_INDEXES) return;
    void *context=FlsGetValue(slot);
    if (context && FlsSetValue(slot,NULL)) release_guest_context(context);
}

static struct guest_com_context *get_guest_context(void)
{
    DWORD slot=context_get_slot(TRUE);
    if (slot==FLS_OUT_OF_INDEXES) return NULL;
    struct guest_com_context *object=FlsGetValue(slot);
    if (object) return object;
    object=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*object));
    if (!object) return NULL;
    object->threading.lpVtbl=&context_threading_vtbl;
    object->callback.lpVtbl=&context_callback_vtbl;
    object->owner=GetCurrentThreadId();
    object->apartment_id=(effective_apartment_state()&1) ? 1 : (DWORD)InterlockedIncrement(&next_apartment_id);
    object->active=TRUE;
    object->refs=1;
    if (!FlsSetValue(slot,object)) {
        context_release(object);
        return NULL;
    }
    return object;
}

HRESULT WINAPI CoGetCallContext(REFIID iid,void **out)
{
    if (!out || !iid) return E_INVALIDARG;
    *out=NULL;
    DWORD slot=context_get_slot(FALSE);
    struct guest_com_context *context=slot==FLS_OUT_OF_INDEXES ? NULL : FlsGetValue(slot);
    if (!context || !context->call_state) return RPC_E_CALL_COMPLETE;
    return IUnknown_QueryInterface(context->call_state,iid,out);
}

HRESULT WINAPI CoSwitchCallContext(IUnknown *context,IUnknown **previous)
{
    if (!previous) return E_POINTER;
    *previous=NULL;
    struct guest_com_context *state=get_guest_context();
    if (!state) return E_OUTOFMEMORY;
    /* The caller owns the lifetime of both context pointers, as in Wine. */
    *previous=state->call_state;
    state->call_state=context;
    return S_OK;
}

static HRESULT com_get_tlsdata(struct tlsdata **data)
{
    struct guest_com_context *state=get_guest_context();
    if (!state) return E_OUTOFMEMORY;
    *data=&state->calls;
    return S_OK;
}

/* Guest calls are in-process. No outbound RPC call can be pending. */
HRESULT WINAPI CoCancelCall(DWORD thread, ULONG timeout)
{
    return RPC_E_CALL_COMPLETE;
}

static const IID context_server_security_id={0x13e,0,0,{0xc0,0,0,0,0,0,0,0x46}};
#define IID_IServerSecurity context_server_security_id
#define TRACE(...) ((void)0)
#include "wine-com-call-security.inc"
#undef TRACE
#undef IID_IServerSecurity

/* Marshal synchronous STA callbacks through the owner's message queue.
 * Accept only registered calls, never a function pointer supplied by a message. */
struct context_call {
    struct context_call *next;
    struct guest_com_context *target;
    PFNCONTEXTCALL function;
    ComCallData *data;
    HRESULT result;
};
static SRWLOCK context_calls_lock=SRWLOCK_INIT;
static struct context_call *context_calls;
static LRESULT CALLBACK context_proc(HWND window,UINT message,WPARAM key,LPARAM param)
{
    if (message!=WM_APP) return message==WM_NCCREATE;
    AcquireSRWLockExclusive(&context_calls_lock);
    struct context_call **link=&context_calls,*call;
    while ((call=*link) && (WPARAM)call!=key) link=&call->next;
    if (call && call->target->window==window && call->target->owner==GetCurrentThreadId())
        *link=call->next;
    else call=NULL;
    ReleaseSRWLockExclusive(&context_calls_lock);
    if (call && call->target->active) call->result=call->function(call->data);
    return 0;
}

static void context_prepare_window(struct guest_com_context *context)
{
    if (context->apartment_id==1 || context->window || context->owner!=GetCurrentThreadId()) return;
    HMODULE user=GetModuleHandleW(L"user32.dll");
    if (!user) return;
    ATOM (WINAPI *reg)(const WNDCLASSEXW *)=(void *)GetProcAddress(user,"RegisterClassExW");
    HWND (WINAPI *create)(DWORD,LPCWSTR,LPCWSTR,DWORD,int,int,int,int,HWND,HMENU,HINSTANCE,void *)=
        (void *)GetProcAddress(user,"CreateWindowExW");
    if (!reg || !create) return;
    WNDCLASSEXW cls={.cbSize=sizeof(cls),.lpfnWndProc=context_proc,
        .hInstance=GetModuleHandleW(L"combase.dll"),.lpszClassName=L"ExecuteCOMContext"};
    if (!reg(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return;
    context->window=create(0,cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,NULL,cls.hInstance,NULL);
}

static HRESULT context_send(struct guest_com_context *context,PFNCONTEXTCALL callback,ComCallData *data)
{
    HMODULE user=GetModuleHandleW(L"user32.dll");
    LRESULT (WINAPI *send)(HWND,UINT,WPARAM,LPARAM)=user ? (void *)GetProcAddress(user,"SendMessageW") : NULL;
    if (!context->window || !send) return RPC_E_WRONG_THREAD;
    struct context_call call={NULL,context,callback,data,RPC_E_DISCONNECTED};
    AcquireSRWLockExclusive(&context_calls_lock);
    call.next=context_calls;
    context_calls=&call;
    ReleaseSRWLockExclusive(&context_calls_lock);
    send(context->window,WM_APP,(WPARAM)&call,0);
    AcquireSRWLockExclusive(&context_calls_lock);
    struct context_call **link=&context_calls;
    while (*link && *link!=&call) link=&(*link)->next;
    if (*link) *link=call.next;
    ReleaseSRWLockExclusive(&context_calls_lock);
    return call.result;
}

static HRESULT context_query(struct guest_com_context *object,REFIID iid,void **out)
{
    if (!out || !iid) return E_INVALIDARG;
    *out=NULL;
    if (agile_same_guid(iid,&context_unknown) || agile_same_guid(iid,&context_threading_id))
        *out=&object->threading;
    else if (agile_same_guid(iid,&context_callback_id)) {
        context_prepare_window(object);
        *out=&object->callback;
    }
    if (!*out) return E_NOINTERFACE;
    InterlockedIncrement(&object->refs);
    return S_OK;
}

#define CONTEXT_ACCESS(type,member) \
static struct guest_com_context *context_from_##member(type *iface) \
{ return CONTAINING_RECORD(iface,struct guest_com_context,member); } \
static HRESULT WINAPI context_##member##_query(type *iface,REFIID iid,void **out) \
{ return context_query(context_from_##member(iface),iid,out); } \
static ULONG WINAPI context_##member##_add(type *iface) \
{ return InterlockedIncrement(&context_from_##member(iface)->refs); } \
static ULONG WINAPI context_##member##_drop(type *iface) \
{ return context_release(context_from_##member(iface)); }
CONTEXT_ACCESS(IComThreadingInfo,threading)
CONTEXT_ACCESS(IContextCallback,callback)
#undef CONTEXT_ACCESS

static HRESULT WINAPI context_apartment(IComThreadingInfo *iface,APTTYPE *type)
{
    APTTYPEQUALIFIER qualifier;
    return CoGetApartmentType(type,&qualifier);
}

static HRESULT WINAPI context_thread_type(IComThreadingInfo *iface,THDTYPE *type)
{
    if (!type) return E_POINTER;
    APTTYPE apartment;
    const HRESULT status=context_apartment(iface,&apartment);
    if (SUCCEEDED(status)) *type=apartment==APTTYPE_MTA ? THDTYPE_BLOCKMESSAGES : THDTYPE_PROCESSMESSAGES;
    return status;
}

static HRESULT WINAPI context_thread_id(IComThreadingInfo *iface,GUID *id)
{
    if (!id) return E_POINTER;
    struct guest_com_context *object=context_from_threading(iface);
    if (!object->active || object->owner!=GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    if (!object->has_logical_thread) {
        HRESULT status=CoCreateGuid(&object->logical_thread);
        if (FAILED(status)) return status;
        object->has_logical_thread=TRUE;
    }
    *id=object->logical_thread;
    return S_OK;
}

static HRESULT WINAPI context_set_thread_id(IComThreadingInfo *iface,REFGUID id)
{
    if (!id) return E_POINTER;
    struct guest_com_context *object=context_from_threading(iface);
    if (!object->active || object->owner!=GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    object->logical_thread=*id;
    object->has_logical_thread=TRUE;
    return S_OK;
}

static HRESULT WINAPI context_invoke(IContextCallback *iface,PFNCONTEXTCALL callback,
                                    ComCallData *data,REFIID iid,int method,IUnknown *object)
{
    if (!callback) return E_INVALIDARG;
    struct guest_com_context *context=context_from_callback(iface);
    if (!InterlockedCompareExchange(&context->active,FALSE,FALSE)) return RPC_E_DISCONNECTED;
    if (context->owner!=GetCurrentThreadId()) {
        if (context->apartment_id!=1) return context_send(context,callback,data);
        if (!(effective_apartment_state()&1)) return RPC_E_WRONG_THREAD;
        return callback(data);
    }
    if (!explicit_apartment_state()) return CO_E_NOTINITIALIZED;
    return callback(data);
}

static const IComThreadingInfoVtbl context_threading_vtbl={
    context_threading_query,context_threading_add,context_threading_drop,
    context_apartment,context_thread_type,context_thread_id,context_set_thread_id,
};
static const IContextCallbackVtbl context_callback_vtbl={
    context_callback_query,context_callback_add,context_callback_drop,context_invoke,
};

HRESULT WINAPI CoGetObjectContext(REFIID iid,void **out)
{
    if (!iid || !out) return E_INVALIDARG;
    *out=NULL;
    if (!explicit_apartment_state()) return CO_E_NOTINITIALIZED;
    struct guest_com_context *object=get_guest_context();
    return object ? context_query(object,iid,out) : E_OUTOFMEMORY;
}

HRESULT WINAPI CoRegisterMessageFilter(IMessageFilter *filter,IMessageFilter **old_filter)
{
    uintptr_t state=explicit_apartment_state();
    if (!state || (state&1)) return CO_E_NOT_SUPPORTED;
    struct guest_com_context *object=get_guest_context();
    if (!object) return E_OUTOFMEMORY;
    if (filter) IMessageFilter_AddRef(filter);
    IMessageFilter *previous=object->filter;
    object->filter=filter;
    if (old_filter) *old_filter=previous;
    else if (previous) IMessageFilter_Release(previous);
    return S_OK;
}

HRESULT WINAPI CoGetContextToken(ULONG_PTR *token)
{
    if (!token) return E_POINTER;
    if (!explicit_apartment_state()) return CO_E_NOTINITIALIZED;
    struct guest_com_context *object=get_guest_context();
    if (!object) return E_OUTOFMEMORY;
    /* Borrow the controlling IUnknown for the lifetime of the apartment. */
    *token=(ULONG_PTR)&object->threading;
    return S_OK;
}

HRESULT WINAPI RoGetApartmentIdentifier(UINT64 *id)
{
    if (!id) return E_INVALIDARG;
    *id=0;
    if (!effective_apartment_state()) return CO_E_NOTINITIALIZED;
    struct guest_com_context *object=get_guest_context();
    if (!object) return E_OUTOFMEMORY;
    *id=object->apartment_id;
    return S_OK;
}

HRESULT WINAPI RoRegisterForApartmentShutdown(IApartmentShutdown *callback,UINT64 *id,
                                              APARTMENT_SHUTDOWN_REGISTRATION_COOKIE *cookie)
{
    if (!callback || !cookie || !id) return E_INVALIDARG;
    *cookie=NULL;
    HRESULT hr=RoGetApartmentIdentifier(id);
    if (FAILED(hr)) return hr;
    struct guest_com_context *context=get_guest_context();
    if (!context) return E_OUTOFMEMORY;
    struct apartment_registration *entry=HeapAlloc(GetProcessHeap(),0,sizeof(*entry));
    if (!entry) return E_OUTOFMEMORY;
    IApartmentShutdown_AddRef(callback);
    entry->callback=callback;
    entry->next=context->registrations;
    context->registrations=entry;
    *cookie=(APARTMENT_SHUTDOWN_REGISTRATION_COOKIE)entry;
    return S_OK;
}

HRESULT WINAPI RoUnregisterForApartmentShutdown(APARTMENT_SHUTDOWN_REGISTRATION_COOKIE cookie)
{
    DWORD slot=context_get_slot(FALSE);
    struct guest_com_context *context=slot==FLS_OUT_OF_INDEXES ? NULL : FlsGetValue(slot);
    if (!context || !cookie) return E_INVALIDARG;
    struct apartment_registration **p=&context->registrations;
    while (*p) {
        struct apartment_registration *entry=*p;
        if ((void *)entry==(void *)cookie) {
            *p=entry->next;
            IApartmentShutdown_Release(entry->callback);
            HeapFree(GetProcessHeap(),0,entry);
            return S_OK;
        }
        p=&entry->next;
    }
    return E_INVALIDARG;
}
