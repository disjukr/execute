/* Completed account lookup adapted from Wine windows.storage/async.c.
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

static const IID web_account_async_iid =
    {0x88c66009,0x12f7,0x58e2,{0x8d,0xbe,0x6e,0xfc,0x62,0x0c,0x85,0xba}};
static const IID web_account_info_iid =
    {0x00000036,0,0,{0xc0,0,0,0,0,0,0,0x46}};

enum web_account_async_state { WEB_ACCOUNT_HANDLER_ASSIGNED = 1, WEB_ACCOUNT_CLOSED = 2 };
enum { WEB_ACCOUNT_ASYNC_COMPLETED = 1 };

struct web_account_operation {
    IInspectable operation;
    IInspectable info;
    LONG refs;
    LONG state;
    ULONG id;
};

struct web_account_handler;
struct web_account_handler_vtbl {
    IUnknownVtbl base;
    HRESULT (WINAPI *Invoke)(struct web_account_handler *, IInspectable *, INT32);
};
struct web_account_handler {
    const struct web_account_handler_vtbl *lpVtbl;
};

static LONG web_account_async_state(struct web_account_operation *operation)
{
    return InterlockedCompareExchange(&operation->state,0,0);
}

static HRESULT web_account_async_query(struct web_account_operation *operation,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (agile_same_guid(iid,&web_account_info_iid)) *out=&operation->info;
    else if (agile_same_guid(iid,&web_account_async_iid) || agile_same_guid(iid,&region_inspectable_iid) ||
             agile_same_guid(iid,&agile_unknown) || agile_same_guid(iid,&agile_marker))
        *out=&operation->operation;
    else return E_NOINTERFACE;
    InterlockedIncrement(&operation->refs);
    return S_OK;
}

static HRESULT WINAPI web_account_operation_query(IInspectable *self,REFIID iid,void **out)
{
    return web_account_async_query((struct web_account_operation *)self,iid,out);
}

static HRESULT WINAPI web_account_info_query(IInspectable *self,REFIID iid,void **out)
{
    return web_account_async_query(CONTAINING_RECORD(self,struct web_account_operation,info),iid,out);
}

static ULONG WINAPI web_account_operation_add(IInspectable *self)
{
    return InterlockedIncrement(&((struct web_account_operation *)self)->refs);
}

static ULONG WINAPI web_account_info_add(IInspectable *self)
{
    return web_account_operation_add(&CONTAINING_RECORD(self,struct web_account_operation,info)->operation);
}

static ULONG WINAPI web_account_operation_release(IInspectable *self)
{
    LONG refs=InterlockedDecrement(&((struct web_account_operation *)self)->refs);
    if (!refs) string_free(self);
    return refs;
}

static ULONG WINAPI web_account_info_release(IInspectable *self)
{
    return web_account_operation_release(&CONTAINING_RECORD(self,struct web_account_operation,info)->operation);
}

static HRESULT WINAPI web_account_async_iids(IInspectable *self,ULONG *count,IID **ids)
{
    const IID supported[]={web_account_async_iid,web_account_info_iid};
    return dragdrop_copy_iids(supported,ARRAYSIZE(supported),count,ids);
}

static HRESULT WINAPI web_account_async_class(IInspectable *self,HSTRING *name)
{
    static const WCHAR class_name[]=
        L"Windows.Foundation.IAsyncOperation`1<Windows.Security.Credentials.WebAccountProvider>";
    return WindowsCreateString(class_name,ARRAYSIZE(class_name)-1,name);
}

static HRESULT WINAPI web_account_trust(IInspectable *self,TrustLevel *trust)
{
    if (!trust) return E_POINTER;
    *trust=BaseTrust;
    return S_OK;
}

static HRESULT WINAPI web_account_put_completed(IInspectable *self,struct web_account_handler *handler)
{
    struct web_account_operation *operation=(struct web_account_operation *)self;
    LONG previous=InterlockedOr(&operation->state,WEB_ACCOUNT_HANDLER_ASSIGNED);
    if (previous&WEB_ACCOUNT_CLOSED) return E_ILLEGAL_METHOD_CALL;
    if (previous&WEB_ACCOUNT_HANDLER_ASSIGNED) return E_ILLEGAL_DELEGATE_ASSIGNMENT;
    /* A completed operation invokes the delegate immediately and releases it. */
    if (handler) {
        web_account_operation_add(self);
        IUnknown_AddRef((IUnknown *)handler);
        handler->lpVtbl->Invoke(handler,self,WEB_ACCOUNT_ASYNC_COMPLETED);
        IUnknown_Release((IUnknown *)handler);
        web_account_operation_release(self);
    }
    return S_OK;
}

static HRESULT WINAPI web_account_get_completed(IInspectable *self,struct web_account_handler **handler)
{
    if (!handler) return E_POINTER;
    *handler=NULL;
    return web_account_async_state((struct web_account_operation *)self)&WEB_ACCOUNT_CLOSED
        ? E_ILLEGAL_METHOD_CALL : S_OK;
}

static HRESULT WINAPI web_account_get_results(IInspectable *self,IInspectable **provider)
{
    if (!provider) return E_POINTER;
    *provider=NULL;
    return web_account_async_state((struct web_account_operation *)self)&WEB_ACCOUNT_CLOSED
        ? E_ILLEGAL_METHOD_CALL : S_OK;
}

static HRESULT WINAPI web_account_get_id(IInspectable *self,ULONG *id)
{
    if (!id) return E_POINTER;
    struct web_account_operation *operation=CONTAINING_RECORD(self,struct web_account_operation,info);
    *id=operation->id;
    return web_account_async_state(operation)&WEB_ACCOUNT_CLOSED ? E_ILLEGAL_METHOD_CALL : S_OK;
}

static HRESULT WINAPI web_account_get_status(IInspectable *self,INT32 *status)
{
    if (!status) return E_POINTER;
    if (web_account_async_state(CONTAINING_RECORD(self,struct web_account_operation,info))&WEB_ACCOUNT_CLOSED)
        return E_ILLEGAL_METHOD_CALL;
    *status=WEB_ACCOUNT_ASYNC_COMPLETED;
    return S_OK;
}

static HRESULT WINAPI web_account_get_error(IInspectable *self,HRESULT *error)
{
    if (!error) return E_POINTER;
    return *error=web_account_async_state(CONTAINING_RECORD(self,struct web_account_operation,info))&WEB_ACCOUNT_CLOSED
        ? E_ILLEGAL_METHOD_CALL : S_OK;
}

static HRESULT WINAPI web_account_cancel(IInspectable *self)
{
    return web_account_async_state(CONTAINING_RECORD(self,struct web_account_operation,info))&WEB_ACCOUNT_CLOSED
        ? E_ILLEGAL_METHOD_CALL : S_OK;
}

static HRESULT WINAPI web_account_close(IInspectable *self)
{
    InterlockedOr(&CONTAINING_RECORD(self,struct web_account_operation,info)->state,WEB_ACCOUNT_CLOSED);
    return S_OK;
}

static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *put_Completed)(IInspectable *,struct web_account_handler *);
    HRESULT (WINAPI *get_Completed)(IInspectable *,struct web_account_handler **);
    HRESULT (WINAPI *GetResults)(IInspectable *,IInspectable **);
} web_account_async_vtable={
    {web_account_operation_query,web_account_operation_add,web_account_operation_release,
     web_account_async_iids,web_account_async_class,web_account_trust},
    web_account_put_completed,web_account_get_completed,web_account_get_results
};

static const struct {
    IInspectableVtbl base;
    HRESULT (WINAPI *get_Id)(IInspectable *,ULONG *);
    HRESULT (WINAPI *get_Status)(IInspectable *,INT32 *);
    HRESULT (WINAPI *get_ErrorCode)(IInspectable *,HRESULT *);
    HRESULT (WINAPI *Cancel)(IInspectable *);
    HRESULT (WINAPI *Close)(IInspectable *);
} web_account_async_info_vtable={
    {web_account_info_query,web_account_info_add,web_account_info_release,
     web_account_async_iids,web_account_async_class,web_account_trust},
    web_account_get_id,web_account_get_status,web_account_get_error,web_account_cancel,web_account_close
};

static HRESULT web_account_async_create(IInspectable **out)
{
    static LONG next_id;
    if (!out) return E_POINTER;
    *out=NULL;
    struct web_account_operation *operation=string_alloc(sizeof(*operation));
    if (!operation) return E_OUTOFMEMORY;
    operation->operation.lpVtbl=&web_account_async_vtable.base;
    operation->info.lpVtbl=&web_account_async_info_vtable.base;
    operation->refs=1;
    operation->state=0;
    operation->id=InterlockedIncrement(&next_id);
    *out=&operation->operation;
    return S_OK;
}
