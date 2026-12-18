/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Per-thread Text Services Framework manager. Guest COM loads the provider
 * through InprocServer32. Keyboard profiles stay in the guest input queue. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <msctf.h>
#include <winternl.h>
#include <olectl.h>
#include "wine-msctf-list.h"
#include "../../process/process-services.h"

unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define malloc(n) HeapAlloc(GetProcessHeap(),0,(n))
#define calloc(n,size) HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,(n)*(size))
#define ARRAY_SIZE(a) ARRAYSIZE(a)
#define free(ptr) HeapFree(GetProcessHeap(),0,(ptr))

const GUID GUID_NULL={0};
static const CLSID thread_mgr_class={0x529a9e6b,0x6587,0x4f23,{0xab,0x9e,0x9c,0x7d,0x68,0x3e,0x3c,0x50}};
static DWORD tlsIndex=TLS_OUT_OF_INDEXES;
static LONG cookie_serial,objects,locks;

typedef struct {
    struct list entry;
    union { IUnknown *pIUnknown; } interfaces;
    DWORD cookie;
} Sink;

typedef struct {
    ITfThreadMgrEx ITfThreadMgrEx_iface;
    ITfCompartmentMgr *compartments;
    ITfSource ITfSource_iface;
    ITfKeystrokeMgr ITfKeystrokeMgr_iface;
    ITfKeyEventSink *key_sink;
    TfClientId key_client;
    BOOL foreground_keys;
    struct list CurrentPreservedKeys;
    LONG refCount;
    DWORD activationCount,flags;
    ITfDocumentMgr *focus;
    HHOOK hook;
    BOOL bound;
    HWND target;
    DWORD document_id;
    WCHAR high;
    struct list documents,timers,ThreadMgrEventSink,ThreadFocusSink,ActiveLanguageProfileNotifySink,
        KeyTraceEventSink,UIElementSink,InputProcessorProfileActivationSink;
} ThreadMgr;

static ThreadMgr *impl_from_ITfThreadMgrEx(ITfThreadMgrEx *iface)
{
    return CONTAINING_RECORD(iface,ThreadMgr,ITfThreadMgrEx_iface);
}

static ThreadMgr *impl_from_ITfSource(ITfSource *iface)
{
    return CONTAINING_RECORD(iface,ThreadMgr,ITfSource_iface);
}

static DWORD new_cookie(void)
{
    DWORD cookie;
    do cookie=(DWORD)InterlockedIncrement(&cookie_serial); while (!cookie || cookie==TF_INVALID_COOKIE);
    return cookie;
}
static DWORD generate_Cookie(DWORD magic,Sink *sink)
{
    return sink->cookie=new_cookie();
}
static void ThreadMgr_Destructor(ThreadMgr *manager);
#include "wine-msctf.inc"
#include "msctf-enum.h"
#include "msctf-compartments.h"
#include "msctf-context.h"
#include "msctf-document.h"
#include "msctf-input.h"
#include "msctf-keys.h"

/* A CoreDispatcher can query TSF even before its UI thread activates a
 * document. Only bound threads can have edits posted by the input broker. */
BOOL WINAPI HasDeferredInputForCoreDispatcher(void)
{
    DWORD error=GetLastError();
    ThreadMgr *thread=TlsGetValue(tlsIndex);
    BOOL pending=thread && thread->bound && GuiRequest(NULL,GUI_TSF_INPUT,GUEST_TSF_PENDING,NULL);
    SetLastError(error);
    return pending;
}

static HRESULT WINAPI ThreadMgr_QueryInterface(ITfThreadMgrEx *iface,REFIID iid,void **out)
{
    ThreadMgr *manager=impl_from_ITfThreadMgrEx(iface);
    if (!out) return E_POINTER;
    *out=NULL;
    if (IsEqualIID(iid,&IID_IUnknown) || IsEqualIID(iid,&IID_ITfThreadMgr) || IsEqualIID(iid,&IID_ITfThreadMgrEx))
        *out=iface;
    else if (IsEqualIID(iid,&IID_ITfSource)) *out=&manager->ITfSource_iface;
    else if (IsEqualIID(iid,&IID_ITfKeystrokeMgr)) *out=&manager->ITfKeystrokeMgr_iface;
    else if (IsEqualIID(iid,&IID_ITfCompartmentMgr)) *out=manager->compartments;
    else return E_NOINTERFACE;
    ThreadMgr_AddRef(iface);
    return S_OK;
}

static HRESULT WINAPI ThreadMgr_ActivateEx(ITfThreadMgrEx *iface,TfClientId *id,DWORD flags)
{
    if (!id) return E_INVALIDARG;
    ThreadMgr *manager=impl_from_ITfThreadMgrEx(iface);
    if (!manager->activationCount++) {
        manager->flags=flags;
        update_input_hook(manager);
    }
    *id=GetCurrentProcessId();
    return S_OK;
}

static HRESULT WINAPI ThreadMgr_Deactivate(ITfThreadMgrEx *iface)
{
    ThreadMgr *manager=impl_from_ITfThreadMgrEx(iface);
    if (!manager->activationCount) return E_UNEXPECTED;
    if (!--manager->activationCount) {
        manager->flags=0;
        update_input_hook(manager);
    }
    return S_OK;
}

static HRESULT WINAPI ThreadMgr_GetActiveFlags(ITfThreadMgrEx *iface,DWORD *flags)
{
    if (!flags) return E_INVALIDARG;
    *flags=impl_from_ITfThreadMgrEx(iface)->flags;
    return S_OK;
}

static HRESULT WINAPI ThreadMgr_SetFocus(ITfThreadMgrEx *iface,ITfDocumentMgr *document)
{
    ThreadMgr *manager=impl_from_ITfThreadMgrEx(iface);
    ITfDocumentMgr *old=manager->focus;
    if (document==old) return S_OK;
    if (document) ITfDocumentMgr_AddRef(document);
    manager->focus=document;
    update_input_hook(manager);
    notify_document(manager,DOC_FOCUS,document,old,NULL);
    if (old) ITfDocumentMgr_Release(old);
    return S_OK;
}

static HRESULT WINAPI associate_focus(ITfThreadMgrEx *iface,HWND hwnd,ITfDocumentMgr *doc,ITfDocumentMgr **previous)
{
    if (!previous) return E_INVALIDARG;
    *previous=NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI get_provider(ITfThreadMgrEx *iface,REFCLSID clsid,ITfFunctionProvider **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    return E_NOINTERFACE;
}
static HRESULT WINAPI enum_providers(ITfThreadMgrEx *iface,IEnumTfFunctionProviders **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    return E_NOTIMPL;
}

static ITfThreadMgrExVtbl manager_methods={
    ThreadMgr_QueryInterface, ThreadMgr_AddRef, ThreadMgr_Release, ThreadMgr_Activate,
    ThreadMgr_Deactivate, create_document,enum_documents,ThreadMgr_GetFocus,
    ThreadMgr_SetFocus,associate_focus,ThreadMgr_IsThreadFocus,get_provider,
    enum_providers,get_compartment,ThreadMgr_ActivateEx,ThreadMgr_GetActiveFlags
};

static HRESULT WINAPI unadvise(ITfSource *iface,DWORD cookie)
{
    ThreadMgr *manager=impl_from_ITfSource(iface);
    struct list *lists[]={&manager->ThreadMgrEventSink,&manager->ThreadFocusSink,
        &manager->ActiveLanguageProfileNotifySink,&manager->KeyTraceEventSink,
        &manager->UIElementSink,&manager->InputProcessorProfileActivationSink};
    for (unsigned i=0;i<ARRAYSIZE(lists);i++) {
        Sink *sink;
        LIST_FOR_EACH_ENTRY(sink,lists[i],Sink,entry) {
            if (sink->cookie!=cookie) continue;
            free_sink(sink);
            return S_OK;
        }
    }
    return CONNECT_E_NOCONNECTION;
}

static ITfSourceVtbl source_methods={
    Source_QueryInterface,Source_AddRef,Source_Release,ThreadMgrSource_AdviseSink,unadvise
};

static void ThreadMgr_Destructor(ThreadMgr *manager)
{
    TlsSetValue(tlsIndex,NULL);
    if (manager->bound) GuiRequest(NULL,GUI_TSF_INPUT,GUEST_TSF_UNBIND,NULL);
    if (manager->hook) UnhookWindowsHookEx(manager->hook);
    release_keys(manager);
    while (!list_empty(&manager->timers))
        cancel_timer(LIST_ENTRY(list_head(&manager->timers),Context,timer_entry));
    while (!list_empty(&manager->documents)) {
        DocumentMgr *doc=LIST_ENTRY(list_head(&manager->documents),DocumentMgr,entry);
        list_remove(&doc->entry);
        doc->thread=NULL;
    }
    free_sinks(&manager->ThreadMgrEventSink);
    free_sinks(&manager->ThreadFocusSink);
    free_sinks(&manager->ActiveLanguageProfileNotifySink);
    free_sinks(&manager->KeyTraceEventSink);
    free_sinks(&manager->UIElementSink);
    free_sinks(&manager->InputProcessorProfileActivationSink);
    if (manager->focus) ITfDocumentMgr_Release(manager->focus);
    CompartmentMgr_Destructor(manager->compartments);
    free(manager);
    InterlockedDecrement(&objects);
}

static HRESULT ThreadMgr_Constructor(IUnknown *outer,IUnknown **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    ThreadMgr *manager=TlsGetValue(tlsIndex);
    if (manager) ThreadMgr_AddRef(&manager->ITfThreadMgrEx_iface);
    else {
        manager=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*manager));
        if (!manager) return E_OUTOFMEMORY;
        manager->ITfThreadMgrEx_iface.lpVtbl=&manager_methods;
        manager->ITfSource_iface.lpVtbl=&source_methods;
        manager->ITfKeystrokeMgr_iface.lpVtbl=&key_methods;
        list_init(&manager->CurrentPreservedKeys);
        manager->refCount=1;
        list_init(&manager->documents);
        list_init(&manager->timers);
        list_init(&manager->ThreadMgrEventSink);
        list_init(&manager->ThreadFocusSink);
        list_init(&manager->ActiveLanguageProfileNotifySink);
        list_init(&manager->KeyTraceEventSink);
        list_init(&manager->UIElementSink);
        list_init(&manager->InputProcessorProfileActivationSink);
        if (FAILED(attach_compartments(&manager->ITfThreadMgrEx_iface,&manager->compartments)) ||
            !TlsSetValue(tlsIndex,manager)) {
            if (manager->compartments) CompartmentMgr_Destructor(manager->compartments);
            free(manager);
            return E_OUTOFMEMORY;
        }
        InterlockedIncrement(&objects);
    }
    *out=(IUnknown *)&manager->ITfThreadMgrEx_iface;
    return S_OK;
}

#include "wine-msctf-api.inc"
__declspec(dllimport) int __cdecl swprintf_s(WCHAR *,size_t,const WCHAR *,...);
NTSYSAPI NTSTATUS WINAPI RtlGUIDFromString(const UNICODE_STRING *,GUID *);
static HRESULT parse_guid(const WCHAR *name,GUID *guid)
{
    UNICODE_STRING text;
    RtlInitUnicodeString(&text,name);
    return RtlGUIDFromString(&text,guid) ? CO_E_CLASSSTRING : S_OK;
}
#include "msctf-atoms.h"
#include "wine-msctf-managers.inc"

typedef struct {
    IClassFactory iface;
    const CLSID *clsid;
    HRESULT (*create)(IUnknown *,IUnknown **);
} Factory;

static HRESULT WINAPI factory_query(IClassFactory *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!IsEqualIID(iid,&IID_IClassFactory) && !IsEqualIID(iid,&IID_IUnknown)) return E_NOINTERFACE;
    *out=iface;
    IClassFactory_AddRef(iface);
    return S_OK;
}
static ULONG WINAPI factory_add(IClassFactory *iface) { return InterlockedIncrement(&objects)+1; }
static ULONG WINAPI factory_release(IClassFactory *iface) { return InterlockedDecrement(&objects)+1; }
static HRESULT WINAPI factory_create(IClassFactory *iface,IUnknown *outer,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    IUnknown *manager;
    HRESULT hr=CONTAINING_RECORD(iface,Factory,iface)->create(outer,&manager);
    if (FAILED(hr)) return hr;
    hr=IUnknown_QueryInterface(manager,iid,out);
    IUnknown_Release(manager);
    return hr;
}
static HRESULT WINAPI factory_lock(IClassFactory *iface,BOOL lock)
{
    if (lock) InterlockedIncrement(&locks);
    else InterlockedDecrement(&locks);
    return S_OK;
}

HRESULT WINAPI DllGetClassObject(REFCLSID clsid,REFIID iid,void **out)
{
    static IClassFactoryVtbl methods={factory_query,factory_add,factory_release,factory_create,factory_lock};
    static Factory factories[]={
        {{&methods},&thread_mgr_class,ThreadMgr_Constructor},
        {{&methods},&CLSID_TF_CategoryMgr,CategoryMgr_Constructor},
        {{&methods},&CLSID_TF_DisplayAttributeMgr,DisplayAttributeMgr_Constructor},
    };
    if (!out) return E_POINTER;
    *out=NULL;
    for (unsigned i=0;i<ARRAYSIZE(factories);i++)
        if (IsEqualCLSID(clsid,factories[i].clsid)) return factory_query(&factories[i].iface,iid,out);
    return CLASS_E_CLASSNOTAVAILABLE;
}

HRESULT WINAPI DllCanUnloadNow(void)
{
    return InterlockedCompareExchange(&objects,0,0) || InterlockedCompareExchange(&locks,0,0) ? S_FALSE : S_OK;
}

BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,void *reserved)
{
    if (reason==DLL_PROCESS_ATTACH) return (tlsIndex=TlsAlloc())!=TLS_OUT_OF_INDEXES;
    if (reason==DLL_PROCESS_DETACH) {
        if (tlsIndex!=TLS_OUT_OF_INDEXES) TlsFree(tlsIndex);
        if (global_compartments) ITfCompartmentMgr_Release(global_compartments);
        if (atoms) free(atoms);
    }
    return TRUE;
}
