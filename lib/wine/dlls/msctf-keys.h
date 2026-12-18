/* SPDX-License-Identifier: LGPL-2.1-or-later */
static ThreadMgr *impl_from_ITfKeystrokeMgr(ITfKeystrokeMgr *iface)
{
    return CONTAINING_RECORD(iface,ThreadMgr,ITfKeystrokeMgr_iface);
}
#include "wine-msctf-keys.inc"

static void release_keys(ThreadMgr *thread)
{
    while (!list_empty(&thread->CurrentPreservedKeys)) {
        PreservedKey *key=LIST_ENTRY(list_head(&thread->CurrentPreservedKeys),PreservedKey,entry);
        list_remove(&key->entry);
        SysFreeString(key->description);
        free(key);
    }
    if (thread->key_sink) ITfKeyEventSink_Release(thread->key_sink);
}

static HRESULT WINAPI advise_keys(ITfKeystrokeMgr *iface,TfClientId client,ITfKeyEventSink *sink,BOOL foreground)
{
    ThreadMgr *thread=impl_from_ITfKeystrokeMgr(iface);
    if (!client || !sink || client!=GetCurrentProcessId()) return E_INVALIDARG;
    if (thread->key_sink) return CONNECT_E_ADVISELIMIT;
    ITfKeyEventSink_AddRef(sink);
    thread->key_sink=sink;
    thread->key_client=client;
    thread->foreground_keys=foreground;
    if (foreground) ITfKeyEventSink_OnSetFocus(sink,TRUE);
    return S_OK;
}
static HRESULT WINAPI unadvise_keys(ITfKeystrokeMgr *iface,TfClientId client)
{
    ThreadMgr *thread=impl_from_ITfKeystrokeMgr(iface);
    if (!client) return E_INVALIDARG;
    if (client!=thread->key_client) return CONNECT_E_NOCONNECTION;
    ITfKeyEventSink *sink=thread->key_sink;
    BOOL foreground=thread->foreground_keys;
    thread->key_sink=NULL;
    thread->foreground_keys=FALSE;
    thread->key_client=0;
    if (foreground) ITfKeyEventSink_OnSetFocus(sink,FALSE);
    ITfKeyEventSink_Release(sink);
    return S_OK;
}
static HRESULT WINAPI foreground_service(ITfKeystrokeMgr *iface,CLSID *service)
{
    /* The client returned by Activate is an application, with no TIP CLSID. */
    if (!service) return E_INVALIDARG;
    *service=GUID_NULL;
    return S_FALSE;
}

/* WPF queries the manager on every key, even without a text service.
 * Leave ordinary key messages in the guest queue unless a sink eats them. */
enum key_op { KEY_TEST_DOWN, KEY_TEST_UP, KEY_DOWN, KEY_UP };
static HRESULT dispatch_key(ITfKeystrokeMgr *iface,WPARAM wp,LPARAM lp,BOOL *eaten,enum key_op op)
{
    if (!eaten) return E_INVALIDARG;
    *eaten=FALSE;
    ThreadMgr *thread=impl_from_ITfKeystrokeMgr(iface);
    ITfKeyEventSink *sink=thread->foreground_keys ? thread->key_sink : NULL;
    if (!sink || !thread->focus) return S_OK;
    ITfContext *ctx=NULL;
    ITfKeyEventSink_AddRef(sink);
    HRESULT hr=ITfDocumentMgr_GetTop(thread->focus,&ctx);
    if (SUCCEEDED(hr) && ctx) {
        switch (op) {
        case KEY_TEST_DOWN: hr=ITfKeyEventSink_OnTestKeyDown(sink,ctx,wp,lp,eaten); break;
        case KEY_TEST_UP: hr=ITfKeyEventSink_OnTestKeyUp(sink,ctx,wp,lp,eaten); break;
        case KEY_DOWN: hr=ITfKeyEventSink_OnKeyDown(sink,ctx,wp,lp,eaten); break;
        case KEY_UP: hr=ITfKeyEventSink_OnKeyUp(sink,ctx,wp,lp,eaten); break;
        }
        ITfContext_Release(ctx);
    }
    ITfKeyEventSink_Release(sink);
    return hr;
}
#define KEY_METHOD(name,op) \
    static HRESULT WINAPI name(ITfKeystrokeMgr *iface,WPARAM wp,LPARAM lp,BOOL *eaten) \
    { return dispatch_key(iface,wp,lp,eaten,op); }
KEY_METHOD(test_key_down,KEY_TEST_DOWN)
KEY_METHOD(test_key_up,KEY_TEST_UP)
KEY_METHOD(key_down,KEY_DOWN)
KEY_METHOD(key_up,KEY_UP)
#undef KEY_METHOD

static PreservedKey *find_preserved_key(ITfKeystrokeMgr *iface,const GUID *guid,const TF_PRESERVEDKEY *combo)
{
    ThreadMgr *thread=impl_from_ITfKeystrokeMgr(iface);
    struct list *entry;
    LIST_FOR_EACH(entry,&thread->CurrentPreservedKeys) {
        PreservedKey *key=LIST_ENTRY(entry,PreservedKey,entry);
        if (guid && !IsEqualGUID(guid,&key->guid)) continue;
        if (combo && (key->prekey.uVKey!=combo->uVKey || key->prekey.uModifiers!=combo->uModifiers)) continue;
        return key;
    }
    return NULL;
}
static HRESULT WINAPI get_preserved_key(ITfKeystrokeMgr *iface,ITfContext *ctx,const TF_PRESERVEDKEY *combo,GUID *guid)
{
    if (!combo || !guid) return E_INVALIDARG;
    PreservedKey *key=find_preserved_key(iface,NULL,combo);
    *guid=key ? key->guid : GUID_NULL;
    return key ? S_OK : S_FALSE;
}
static HRESULT WINAPI set_key_description(ITfKeystrokeMgr *iface,REFGUID guid,const WCHAR *text,ULONG count)
{
    if (!guid || (!text && count)) return E_INVALIDARG;
    PreservedKey *key=find_preserved_key(iface,guid,NULL);
    if (!key) return CONNECT_E_NOCONNECTION;
    BSTR copy=count ? SysAllocStringLen(text,count) : NULL;
    if (count && !copy) return E_OUTOFMEMORY;
    SysFreeString(key->description);
    key->description=copy;
    return S_OK;
}
static HRESULT WINAPI get_key_description(ITfKeystrokeMgr *iface,REFGUID guid,BSTR *out)
{
    if (!guid || !out) return E_INVALIDARG;
    *out=NULL;
    PreservedKey *key=find_preserved_key(iface,guid,NULL);
    if (!key) return CONNECT_E_NOCONNECTION;
    *out=SysAllocStringLen(key->description,SysStringLen(key->description));
    return *out ? S_OK : E_OUTOFMEMORY;
}
static HRESULT WINAPI simulate_key(ITfKeystrokeMgr *iface,ITfContext *ctx,REFGUID guid,BOOL *eaten)
{
    if (!guid || !eaten) return E_INVALIDARG;
    *eaten=FALSE;
    ThreadMgr *thread=impl_from_ITfKeystrokeMgr(iface);
    PreservedKey *key=find_preserved_key(iface,guid,NULL);
    if (!key || key->tid!=thread->key_client) return S_FALSE;
    ITfKeyEventSink *sink=thread->key_sink;
    ITfKeyEventSink_AddRef(sink);
    HRESULT hr=ITfKeyEventSink_OnPreservedKey(sink,ctx,guid,eaten);
    ITfKeyEventSink_Release(sink);
    return hr;
}
static ITfKeystrokeMgrVtbl key_methods={
    KeystrokeMgr_QueryInterface,KeystrokeMgr_AddRef,KeystrokeMgr_Release,
    advise_keys,unadvise_keys,foreground_service,test_key_down,test_key_up,key_down,key_up,
    get_preserved_key,KeystrokeMgr_IsPreservedKey,KeystrokeMgr_PreserveKey,KeystrokeMgr_UnpreserveKey,
    set_key_description,get_key_description,simulate_key
};
