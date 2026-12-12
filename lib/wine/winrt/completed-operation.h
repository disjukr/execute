/* Completed object lookup adapted from Wine windows.storage/async.c.
 * Copyright 2022 Bernhard Kölbl for CodeWeavers
 * Copyright 2022 Rémi Bernon for CodeWeavers
 * Copyright 2026 Conor McCarthy for CodeWeavers
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef E_ILLEGAL_METHOD_CALL
#define E_ILLEGAL_METHOD_CALL ((HRESULT)0x8000000e)
#endif
#ifndef E_ILLEGAL_DELEGATE_ASSIGNMENT
#define E_ILLEGAL_DELEGATE_ASSIGNMENT ((HRESULT)0x80000018)
#endif


static const IID completed_info_iid =
    {0x00000036,0,0,{0xc0,0,0,0,0,0,0,0x46}};

enum completed_async_state { COMPLETED_HANDLER_ASSIGNED = 1, COMPLETED_CLOSED = 2 };
enum { LOOKUP_SUCCEEDED = 1, LOOKUP_FAILED = 3 };

struct completed_operation {
    IInspectable operation;
    IInspectable info;
    LONG refs;
    LONG state;
    ULONG id;
    HRESULT error;
    IInspectable *result;
    const IID *result_type;
    UINT32 count;
};

struct completed_handler;
struct completed_handler_vtbl {
    IUnknownVtbl base;
    HRESULT (WINAPI *Invoke)(struct completed_handler *, IInspectable *, INT32);
};
struct completed_handler {
    const struct completed_handler_vtbl *lpVtbl;
};

static LONG completed_async_state(struct completed_operation *operation)
{
    return InterlockedCompareExchange(&operation->state,0,0);
}

static HRESULT completed_async_query(struct completed_operation *operation,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (completed_guid(iid,&completed_info_iid)) *out=&operation->info;
    else if (completed_guid(iid,operation->result_type) || completed_guid(iid,&completed_inspectable) ||
             completed_guid(iid,&completed_unknown) || completed_guid(iid,&completed_marker))
        *out=&operation->operation;
    else return E_NOINTERFACE;
    InterlockedIncrement(&operation->refs);
    return S_OK;
}

static HRESULT WINAPI completed_operation_query(IInspectable *self,REFIID iid,void **out)
{
    return completed_async_query((struct completed_operation *)self,iid,out);
}

static HRESULT WINAPI completed_info_query(IInspectable *self,REFIID iid,void **out)
{
    return completed_async_query(CONTAINING_RECORD(self,struct completed_operation,info),iid,out);
}

static ULONG WINAPI completed_operation_add(IInspectable *self)
{
    return InterlockedIncrement(&((struct completed_operation *)self)->refs);
}

static ULONG WINAPI completed_info_add(IInspectable *self)
{
    return completed_operation_add(&CONTAINING_RECORD(self,struct completed_operation,info)->operation);
}

static ULONG WINAPI completed_operation_release(IInspectable *self)
{
    LONG refs=InterlockedDecrement(&((struct completed_operation *)self)->refs);
    if (!refs) {
        IInspectable *result=((struct completed_operation *)self)->result;
        if (result) IInspectable_Release(result);
        completed_free(self);
    }
    return refs;
}

static ULONG WINAPI completed_info_release(IInspectable *self)
{
    return completed_operation_release(&CONTAINING_RECORD(self,struct completed_operation,info)->operation);
}

static struct completed_operation *completed_from_interface(IInspectable *self)
{
    return self->lpVtbl->QueryInterface==completed_info_query ?
        CONTAINING_RECORD(self,struct completed_operation,info) : (struct completed_operation *)self;
}

static HRESULT WINAPI completed_async_iids(IInspectable *self,ULONG *count,IID **ids)
{
    const IID supported[]={*completed_from_interface(self)->result_type,completed_info_iid};
    return completed_copy_iids(supported,ARRAYSIZE(supported),count,ids);
}

static HRESULT WINAPI completed_async_class(IInspectable *self,HSTRING *name)
{
    if (!name) return E_POINTER;
    *name=NULL;
    if (completed_from_interface(self)->result_type!=&completed_result_iid) return E_NOTIMPL;
    return completed_class_name(name);
}

static HRESULT WINAPI completed_trust(IInspectable *self,TrustLevel *trust)
{
    if (!trust) return E_POINTER;
    *trust=BaseTrust;
    return S_OK;
}

static HRESULT WINAPI completed_put_completed(IInspectable *self,struct completed_handler *handler)
{
    struct completed_operation *operation=(struct completed_operation *)self;
    LONG previous=InterlockedOr(&operation->state,COMPLETED_HANDLER_ASSIGNED);
    if (previous&COMPLETED_CLOSED) return E_ILLEGAL_METHOD_CALL;
    if (previous&COMPLETED_HANDLER_ASSIGNED) return E_ILLEGAL_DELEGATE_ASSIGNMENT;
    /* A completed operation invokes the delegate immediately and releases it. */
    if (handler) {
        completed_operation_add(self);
        IUnknown_AddRef((IUnknown *)handler);
        handler->lpVtbl->Invoke(handler,self,FAILED(operation->error) ? LOOKUP_FAILED : LOOKUP_SUCCEEDED);
        IUnknown_Release((IUnknown *)handler);
        completed_operation_release(self);
    }
    return S_OK;
}

static HRESULT WINAPI completed_get_completed(IInspectable *self,struct completed_handler **handler)
{
    if (!handler) return E_POINTER;
    *handler=NULL;
    return completed_async_state((struct completed_operation *)self)&COMPLETED_CLOSED
        ? E_ILLEGAL_METHOD_CALL : S_OK;
}

static HRESULT WINAPI completed_get_results(IInspectable *self,IInspectable **result_out)
{
    if (!result_out) return E_POINTER;
    *result_out=NULL;
    struct completed_operation *operation=(struct completed_operation *)self;
    if (completed_async_state(operation)&COMPLETED_CLOSED) return E_ILLEGAL_METHOD_CALL;
    if (FAILED(operation->error)) return operation->error;
    *result_out=operation->result;
    if (*result_out) IInspectable_AddRef(*result_out);
    return S_OK;
}

static HRESULT WINAPI completed_get_id(IInspectable *self,ULONG *id)
{
    if (!id) return E_POINTER;
    struct completed_operation *operation=CONTAINING_RECORD(self,struct completed_operation,info);
    *id=operation->id;
    return completed_async_state(operation)&COMPLETED_CLOSED ? E_ILLEGAL_METHOD_CALL : S_OK;
}

static HRESULT WINAPI completed_get_status(IInspectable *self,INT32 *status)
{
    if (!status) return E_POINTER;
    if (completed_async_state(CONTAINING_RECORD(self,struct completed_operation,info))&COMPLETED_CLOSED)
        return E_ILLEGAL_METHOD_CALL;
    *status=FAILED(CONTAINING_RECORD(self,struct completed_operation,info)->error) ? LOOKUP_FAILED : LOOKUP_SUCCEEDED;
    return S_OK;
}

static HRESULT WINAPI completed_get_error(IInspectable *self,HRESULT *error)
{
    if (!error) return E_POINTER;
    struct completed_operation *op=CONTAINING_RECORD(self,struct completed_operation,info);
    if (completed_async_state(op)&COMPLETED_CLOSED) return E_ILLEGAL_METHOD_CALL;
    *error=op->error;
    return S_OK;
}

static HRESULT WINAPI completed_cancel(IInspectable *self)
{
    return completed_async_state(CONTAINING_RECORD(self,struct completed_operation,info))&COMPLETED_CLOSED
        ? E_ILLEGAL_METHOD_CALL : S_OK;
}

static HRESULT WINAPI completed_close(IInspectable *self)
{
    InterlockedOr(&CONTAINING_RECORD(self,struct completed_operation,info)->state,COMPLETED_CLOSED);
    return S_OK;
}

static struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *put_Completed)(IInspectable *,struct completed_handler *);
    HRESULT (WINAPI *get_Completed)(IInspectable *,struct completed_handler **);
    HRESULT (WINAPI *GetResults)(IInspectable *,IInspectable **);
} completed_async_vtable={
    {completed_operation_query,completed_operation_add,completed_operation_release,
     completed_async_iids,completed_async_class,completed_trust},
    completed_put_completed,completed_get_completed,completed_get_results
};

static struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *get_Id)(IInspectable *,ULONG *);
    HRESULT (WINAPI *get_Status)(IInspectable *,INT32 *);
    HRESULT (WINAPI *get_ErrorCode)(IInspectable *,HRESULT *);
    HRESULT (WINAPI *Cancel)(IInspectable *);
    HRESULT (WINAPI *Close)(IInspectable *);
} completed_async_info_vtable={
    {completed_info_query,completed_info_add,completed_info_release,
     completed_async_iids,completed_async_class,completed_trust},
    completed_get_id,completed_get_status,completed_get_error,completed_cancel,completed_close
};

static HRESULT completed_async_create(HRESULT error,IInspectable *result,IInspectable **out)
{
    static LONG next_id;
    if (!out) return E_POINTER;
    *out=NULL;
    struct completed_operation *operation=completed_alloc(sizeof(*operation));
    if (!operation) return E_OUTOFMEMORY;
    operation->operation.lpVtbl=&completed_async_vtable.base;
    operation->info.lpVtbl=&completed_async_info_vtable.base;
    operation->error=error;
    operation->result=result;
    operation->result_type=&completed_result_iid;
    operation->count=0;
    if (result) IInspectable_AddRef(result);
    operation->refs=1;
    operation->state=0;
    operation->id=InterlockedIncrement(&next_id);
    *out=&operation->operation;
    return S_OK;
}
