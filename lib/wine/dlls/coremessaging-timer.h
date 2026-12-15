/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Windows.System.DispatcherQueueTimer and Microsoft.UI.Dispatching use
 * different parameterized delegate IIDs. Keep the App SDK timer on its own
 * dispatcher, adapting Tick at registration and its sender at invocation. */
struct system_timer {
    struct local_message object;
    LONG weak;
};
struct timer_tick {
    const FARPROC *methods;
    LONG refs;
    struct system_timer *timer;
    IUnknown *handler;
};

static void timer_weak_drop(struct system_timer *timer)
{
    if (!InterlockedDecrement(&timer->weak)) HeapFree(GetProcessHeap(),0,timer);
}
static ULONG WINAPI timer_release(struct system_timer *timer)
{
    LONG refs=InterlockedDecrement(&timer->object.refs);
    if (!refs) {
        IUnknown *inner=timer->object.dispatcher;
        inner->lpVtbl->Release(inner);
        timer_weak_drop(timer);
    }
    return refs;
}
static HRESULT WINAPI timer_query(struct system_timer *timer,REFIID iid,void **out)
{
    static const IID system_id={0x5feabb1d,0xa31c,0x4727,{0xb1,0xac,0x37,0x45,0x46,0x49,0xd5,0x6a}};
    static const IID inspectable={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
    if (!iid || !out) return E_POINTER;
    if (queue_iid_equal(iid,&system_id) || queue_iid_equal(iid,&inspectable)) {
        local_add(&timer->object);
        *out=timer;
        return S_OK;
    }
    return local_query(&timer->object,iid,out);
}
static ULONG WINAPI tick_add(struct timer_tick *tick)
{ return InterlockedIncrement(&tick->refs); }
static ULONG WINAPI tick_release(struct timer_tick *tick)
{
    LONG refs=InterlockedDecrement(&tick->refs);
    if (!refs) {
        tick->handler->lpVtbl->Release(tick->handler);
        timer_weak_drop(tick->timer);
        HeapFree(GetProcessHeap(),0,tick);
    }
    return refs;
}
static HRESULT WINAPI tick_query(struct timer_tick *tick,REFIID iid,void **out)
{
    static const IID unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    static const IID sdk_tick={0x2182a2ac,0x7545,0x566a,{0x98,0x4f,0xb1,0x0f,0x07,0xba,0xb0,0x89}};
    if (!iid || !out) return E_POINTER;
    *out=NULL;
    static const IID agile={0x94ea2b94,0xe9cc,0x49e0,{0xc0,0xff,0xee,0x64,0xca,0x8f,0x5b,0x90}};
    if (queue_iid_equal(iid,&agile)) {
        /* Forward agility only when the actual delegate is agile. */
        IUnknown *marker;
        HRESULT hr=tick->handler->lpVtbl->QueryInterface(tick->handler,iid,(void **)&marker);
        if (FAILED(hr)) return hr;
        marker->lpVtbl->Release(marker);
    } else if (!queue_iid_equal(iid,&unknown) && !queue_iid_equal(iid,&sdk_tick)) return E_NOINTERFACE;
    *out=tick;
    tick_add(tick);
    return S_OK;
}

static HRESULT WINAPI tick_invoke(struct timer_tick *tick,IUnknown *sender,IUnknown *args)
{
    /* Holding the timer strongly in its own event subscription creates a
     * reference cycle. Promote the weak reference only during delivery. */
    struct system_timer *timer=tick->timer;
    LONG refs=InterlockedCompareExchange(&timer->object.refs,0,0);
    for (;;) {
        if (!refs) return S_OK;
        LONG old=InterlockedCompareExchange(&timer->object.refs,refs+1,refs);
        if (old==refs) break;
        refs=old;
    }
    typedef HRESULT (WINAPI *invoke)(IUnknown *,struct system_timer *,IUnknown *);
    HRESULT hr=((invoke *)tick->handler->lpVtbl)[3](tick->handler,timer,args);
    timer_release(timer);
    return hr;
}

static HRESULT WINAPI timer_add_tick(struct system_timer *timer,IUnknown *handler,INT64 *token)
{
    static const IID system_tick={0x8b5644c8,0x8b57,0x50ce,{0x89,0x33,0x7a,0xb2,0xcc,0x5a,0x14,0xef}};
    static const FARPROC methods[]={(FARPROC)tick_query,(FARPROC)tick_add,(FARPROC)tick_release,(FARPROC)tick_invoke};
    if (!handler || !token) return E_POINTER;
    struct timer_tick *tick=HeapAlloc(GetProcessHeap(),0,sizeof(*tick));
    if (!tick) return E_OUTOFMEMORY;
    HRESULT hr=handler->lpVtbl->QueryInterface(handler,&system_tick,(void **)&tick->handler);
    if (FAILED(hr)) { HeapFree(GetProcessHeap(),0,tick); return hr; }
    tick->methods=methods;
    tick->refs=1;
    tick->timer=timer;
    InterlockedIncrement(&timer->weak);
    typedef HRESULT (WINAPI *subscribe)(IUnknown *,struct timer_tick *,INT64 *);
    IUnknown *inner=timer->object.dispatcher;
    hr=((subscribe *)inner->lpVtbl)[13](inner,tick,token);
    tick_release(tick);
    return hr;
}

static HRESULT WINAPI create_system_timer(struct local_message *queue,IUnknown **out)
{
    static const FARPROC methods[]={
        (FARPROC)timer_query,(FARPROC)local_add,(FARPROC)timer_release,
        (FARPROC)queue_method_3,(FARPROC)queue_method_4,(FARPROC)queue_method_5,
        (FARPROC)queue_method_6,(FARPROC)queue_method_7,(FARPROC)queue_method_8,
        (FARPROC)queue_method_9,(FARPROC)queue_method_10,(FARPROC)queue_method_11,(FARPROC)queue_method_12,
        (FARPROC)timer_add_tick,(FARPROC)queue_method_14
    };
    if (!out) return E_POINTER;
    *out=NULL;
    struct system_timer *timer=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*timer));
    if (!timer) return E_OUTOFMEMORY;
    typedef HRESULT (WINAPI *create)(IUnknown *,IUnknown **);
    IUnknown *inner=queue->dispatcher;
    HRESULT hr=((create *)inner->lpVtbl)[6](inner,&timer->object.dispatcher);
    if (FAILED(hr) || !timer->object.dispatcher) {
        HeapFree(GetProcessHeap(),0,timer);
        return FAILED(hr) ? hr : E_UNEXPECTED;
    }
    timer->weak=timer->object.refs=1;
    timer->object.methods=methods;
    *out=(IUnknown *)timer;
    return S_OK;
}
