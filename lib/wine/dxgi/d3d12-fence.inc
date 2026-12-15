/* SPDX-License-Identifier: LGPL-2.1-or-later
 * CPU signals are immediate. A queue signal must retire previously
 * submitted GPU work before waking a guest event or recycling an upload. */
struct waiter { HANDLE event; UINT64 value; struct waiter *next; };
struct fence { struct object obj; SRWLOCK lock; UINT64 value; struct waiter *waiters; };
static void destroy_fence(struct object *o)
{
    struct waiter *w=((struct fence *)o)->waiters;
    while (w) {
        struct waiter *next=w->next;
        CloseHandle(w->event);
        release_mem(w);
        w=next;
    }
}
static HRESULT WINAPI dev_CreateFence(ID3D12Device *i,UINT64 value,D3D12_FENCE_FLAGS flags,REFIID id,void **out)
{
    if (out) *out=NULL;
    if (flags) return E_NOTIMPL;
    struct fence *f=new_object((struct device *)i,sizeof(*f),&fence_vtbl,destroy_fence);
    if (f) f->value=value;
    return publish(f,id,out);
}
static UINT64 WINAPI fence_GetCompletedValue(ID3D12Fence *i)
{
    struct fence *f=(struct fence *)i;
    return f->obj.device->removed ? UINT64_MAX : (UINT64)InterlockedCompareExchange64((LONG64 *)&f->value,0,0);
}
static HRESULT WINAPI fence_Signal(ID3D12Fence *i,UINT64 value)
{
    struct fence *f=(struct fence *)i;
    AcquireSRWLockExclusive(&f->lock);
    InterlockedExchange64((LONG64 *)&f->value,value);
    struct waiter **ptr=&f->waiters;
    while (*ptr) {
        struct waiter *w=*ptr;
        if (w->value>value) { ptr=&w->next; continue; }
        *ptr=w->next;
        SetEvent(w->event);
        CloseHandle(w->event);
        release_mem(w);
    }
    ReleaseSRWLockExclusive(&f->lock);
    return S_OK;
}
static HRESULT WINAPI fence_SetEventOnCompletion(ID3D12Fence *i,UINT64 value,HANDLE event)
{
    struct fence *f=(struct fence *)i;
    BOOL block=!event;
    if (block && !(event=CreateEventW(NULL,FALSE,FALSE,NULL))) return E_OUTOFMEMORY;
    HRESULT hr=S_OK;
    AcquireSRWLockExclusive(&f->lock);
    if (value<=f->value) hr=SetEvent(event) ? S_OK : E_INVALIDARG;
    else {
        struct waiter *w=allocate(sizeof(*w));
        if (!w) hr=E_OUTOFMEMORY;
        else if (!DuplicateHandle(GetCurrentProcess(),event,GetCurrentProcess(),&w->event,0,FALSE,DUPLICATE_SAME_ACCESS)) {
            release_mem(w);
            hr=E_INVALIDARG;
        } else {
            w->value=value;
            w->next=f->waiters;
            f->waiters=w;
        }
    }
    ReleaseSRWLockExclusive(&f->lock);
    if (block) {
        if (SUCCEEDED(hr) && WaitForSingleObject(event,INFINITE)!=WAIT_OBJECT_0) hr=E_FAIL;
        CloseHandle(event);
    }
    return hr;
}
static HRESULT WINAPI queue_Signal(ID3D12CommandQueue *i,ID3D12Fence *f,UINT64 value)
{
    struct device *d=((struct object *)i)->device;
    if (!valid_child(d,f,&fence_vtbl)) return E_INVALIDARG;
    if (d->removed) return DXGI_ERROR_DEVICE_REMOVED;
    AcquireSRWLockExclusive(&d->submit_lock);
    HRESULT hr=IDXGIDevice3_EnqueueSetEvent(d->dxgi,d->submitted);
    if (SUCCEEDED(hr) && WaitForSingleObject(d->submitted,INFINITE)!=WAIT_OBJECT_0) hr=E_FAIL;
    if (SUCCEEDED(hr)) hr=fence_Signal(f,value);
    ReleaseSRWLockExclusive(&d->submit_lock);
    return hr;
}
static HRESULT WINAPI queue_Wait(ID3D12CommandQueue *i,ID3D12Fence *f,UINT64 value)
{
    if (!valid_child(((struct object *)i)->device,f,&fence_vtbl)) return E_INVALIDARG;
    return fence_GetCompletedValue(f)>=value ? S_OK : E_NOTIMPL;
}
