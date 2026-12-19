/* Wine shell32/shell32_main.c window_prop_store, with storage for the
 * window's AppUserModel properties. No host shell is involved.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <propsys.h>

static const GUID shell_ipropertystore={0x886d8eeb,0x8cf2,0x4446,{0x8d,0x02,0xcd,0xba,0x1d,0xbd,0xcf,0x99}};
struct shell_window_value {
    struct shell_window_value *next;
    PROPERTYKEY key;
    PROPVARIANT value;
};
struct shell_window_store {
    IPropertyStore iface;
    LONG refs;
    HWND window;
    struct shell_window_store *next;
    struct shell_window_value *values;
};
static SRWLOCK shell_store_lock=SRWLOCK_INIT;
static struct shell_window_store *shell_stores;

static struct shell_window_store *window_store(IPropertyStore *iface)
{
    return CONTAINING_RECORD(iface,struct shell_window_store,iface);
}
static ULONG WINAPI window_store_addref(IPropertyStore *iface)
{
    return InterlockedIncrement(&window_store(iface)->refs);
}
static void window_value_free(struct shell_window_value *entry)
{
    if (entry->value.vt==VT_LPWSTR) HeapFree(GetProcessHeap(),0,entry->value.pwszVal);
    HeapFree(GetProcessHeap(),0,entry);
}
static ULONG WINAPI window_store_release(IPropertyStore *iface)
{
    struct shell_window_store *store=window_store(iface);
    LONG refs=InterlockedDecrement(&store->refs);
    if (!refs) {
        while (store->values) {
            struct shell_window_value *entry=store->values;
            store->values=entry->next;
            window_value_free(entry);
        }
        HeapFree(GetProcessHeap(),0,store);
    }
    return refs;
}
static HRESULT WINAPI window_store_query(IPropertyStore *iface,REFIID id,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!id) return E_INVALIDARG;
    if (!shell_is_equal_id(id,&shell_iunknown) && !shell_is_equal_id(id,&shell_ipropertystore))
        return E_NOINTERFACE;
    window_store_addref(iface);
    *out=iface;
    return S_OK;
}
static HRESULT WINAPI window_store_count(IPropertyStore *iface,DWORD *count)
{
    if (!count) return E_POINTER;
    DWORD n=0;
    AcquireSRWLockShared(&shell_store_lock);
    for (struct shell_window_value *v=window_store(iface)->values;v;v=v->next) n++;
    ReleaseSRWLockShared(&shell_store_lock);
    *count=n;
    return S_OK;
}
static HRESULT WINAPI window_store_at(IPropertyStore *iface,DWORD index,PROPERTYKEY *key)
{
    if (!key) return E_POINTER;
    AcquireSRWLockShared(&shell_store_lock);
    struct shell_window_value *v=window_store(iface)->values;
    while (v && index--) v=v->next;
    if (v) *key=v->key;
    ReleaseSRWLockShared(&shell_store_lock);
    return v ? S_OK : E_INVALIDARG;
}
static struct shell_window_value **window_store_find(IPropertyStore *iface,REFPROPERTYKEY key)
{
    struct shell_window_value **p=&window_store(iface)->values;
    while (*p && ((*p)->key.pid!=key->pid || !shell_is_equal_id(&(*p)->key.fmtid,&key->fmtid))) p=&(*p)->next;
    return p;
}
static HRESULT WINAPI window_store_get(IPropertyStore *iface,REFPROPERTYKEY key,PROPVARIANT *out)
{
    if (!out || !key) return E_POINTER;
    HRESULT hr=S_OK;
    *out=(PROPVARIANT){0};
    AcquireSRWLockShared(&shell_store_lock);
    struct shell_window_value *v=*window_store_find(iface,key);
    if (v && v->value.vt==VT_LPWSTR) {
        const WCHAR *s=v->value.pwszVal;
        WCHAR *copy=shell_item_task_alloc((shell_strlen(s)+1)*sizeof(*s));
        if (!copy) hr=E_OUTOFMEMORY;
        else { out->vt=VT_LPWSTR; out->pwszVal=shell_strcpy(copy,s); }
    } else if (v) *out=v->value;
    ReleaseSRWLockShared(&shell_store_lock);
    return hr;
}
static HRESULT WINAPI window_store_set(IPropertyStore *iface,REFPROPERTYKEY key,REFPROPVARIANT value)
{
    if (!key || !value) return E_POINTER;
    struct shell_window_value *item=NULL;
    if (value->vt!=VT_EMPTY) {
        if (value->vt!=VT_LPWSTR && value->vt!=VT_BOOL && value->vt!=VT_UI4 && value->vt!=VT_I4)
            return DISP_E_TYPEMISMATCH;
        if (value->vt==VT_LPWSTR && !value->pwszVal) return E_INVALIDARG;
        item=HeapAlloc(GetProcessHeap(),0,sizeof(*item));
        if (!item) return E_OUTOFMEMORY;
        item->key=*key;
        item->value=*value;
        if (value->vt==VT_LPWSTR) {
            const WCHAR *s=value->pwszVal;
            WCHAR *copy=HeapAlloc(GetProcessHeap(),0,(shell_strlen(s)+1)*sizeof(*s));
            if (!copy) { HeapFree(GetProcessHeap(),0,item); return E_OUTOFMEMORY; }
            item->value.pwszVal=shell_strcpy(copy,s);
        }
    }
    AcquireSRWLockExclusive(&shell_store_lock);
    struct shell_window_value **slot=window_store_find(iface,key),*previous=*slot;
    if (previous) *slot=previous->next;
    if (item) { item->next=*slot; *slot=item; }
    ReleaseSRWLockExclusive(&shell_store_lock);
    if (previous) window_value_free(previous);
    return S_OK;
}
static HRESULT WINAPI window_store_commit(IPropertyStore *iface)
{
    /* Window properties are immediate and have no durable backing. */
    return shell_is_window(window_store(iface)->window) ? S_OK : HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
}
static const IPropertyStoreVtbl shell_window_store_vtbl={
    window_store_query,window_store_addref,window_store_release,window_store_count,
    window_store_at,window_store_get,window_store_set,window_store_commit
};
HRESULT WINAPI SHGetPropertyStoreForWindow(HWND window,REFIID id,void **out)
{
    DWORD pid;
    if (!out) return E_POINTER;
    *out=NULL;
    if (!WindowQuery(window,GUI_QUERY_WINDOW_THREAD,(ULONG_PTR)&pid)) return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    if (pid!=GetCurrentProcessId()) return E_ACCESSDENIED;
    /* The directory holds one reference per live window. Prune destroyed
     * windows on lookup without invalidating outstanding COM references. */
    AcquireSRWLockExclusive(&shell_store_lock);
    struct shell_window_store **p=&shell_stores,*store=NULL;
    while (*p) {
        struct shell_window_store *s=*p;
        if (!shell_is_window(s->window)) {
            *p=s->next;
            window_store_release(&s->iface);
        } else {
            if (s->window==window) store=s;
            p=&s->next;
        }
    }
    if (!store && (store=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*store)))) {
        store->iface.lpVtbl=(IPropertyStoreVtbl *)&shell_window_store_vtbl;
        store->refs=1;
        store->window=window;
        *p=store;
    }
    HRESULT hr=store ? window_store_query(&store->iface,id,out) : E_OUTOFMEMORY;
    ReleaseSRWLockExclusive(&shell_store_lock);
    return hr;
}
