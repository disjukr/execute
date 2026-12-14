#define COBJMACROS
#define CONST_VTABLE
#define INITGUID
#define __INLINE_ISEQUAL_GUID
#include <windows.h>
#include <oleauto.h>
#include <uiautomationcore.h>
#include <uiautomationcoreapi.h>
#include <uiautomationclient.h>

static void *host_provider_calloc(SIZE_T count, SIZE_T size)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, count * size);
}

static void host_provider_free(void *value)
{
    HeapFree(GetProcessHeap(), 0, value);
}

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define UIA_RUNTIME_ID_PREFIX 42
#define calloc host_provider_calloc
#define free host_provider_free
#include "wine-uia-hwnd-host.inc"

/* The desktop currently exposes HWND-backed providers inside one guest.
 * Never put a guest COM pointer into a cross-process WM_GETOBJECT result. */
struct provider_node {
    struct provider_node *next;
    IRawElementProviderSimple *provider;
    HWND hwnd;
};
static SRWLOCK nodes_lock = SRWLOCK_INIT;
static struct provider_node *nodes;

HRESULT WINAPI UiaNodeFromProvider(IRawElementProviderSimple *provider,HUIANODE *out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!provider) return E_INVALIDARG;
    enum ProviderOptions options;
    HRESULT hr=IRawElementProviderSimple_get_ProviderOptions(provider,&options);
    if (FAILED(hr)) return hr;
    HWND hwnd=get_hwnd_from_provider(provider);
    if (!hwnd) return E_NOTIMPL;
    if (!IsWindow(hwnd)) return UIA_E_ELEMENTNOTAVAILABLE;
    struct provider_node *node=calloc(1,sizeof(*node));
    if (!node) return E_OUTOFMEMORY;
    IRawElementProviderSimple_AddRef(provider);
    node->provider=provider;
    node->hwnd=hwnd;
    AcquireSRWLockExclusive(&nodes_lock);
    node->next=nodes;
    nodes=node;
    ReleaseSRWLockExclusive(&nodes_lock);
    *out=(HUIANODE)node;
    return S_OK;
}

BOOL WINAPI UiaNodeRelease(HUIANODE handle)
{
    AcquireSRWLockExclusive(&nodes_lock);
    struct provider_node **slot=&nodes;
    while (*slot && (HUIANODE)*slot!=handle) slot=&(*slot)->next;
    struct provider_node *node=*slot;
    if (node) *slot=node->next;
    ReleaseSRWLockExclusive(&nodes_lock);
    if (!node) return FALSE;
    IRawElementProviderSimple_Release(node->provider);
    free(node);
    return TRUE;
}

HRESULT WINAPI UiaGetRuntimeId(HUIANODE handle,SAFEARRAY **id)
{
    if (!id) return E_INVALIDARG;
    *id=NULL;
    AcquireSRWLockShared(&nodes_lock);
    struct provider_node *node=nodes;
    while (node && (HUIANODE)node!=handle) node=node->next;
    HWND hwnd=node ? node->hwnd : NULL;
    ReleaseSRWLockShared(&nodes_lock);
    if (!node) return E_INVALIDARG;
    if (!hwnd || !IsWindow(hwnd)) return UIA_E_ELEMENTNOTAVAILABLE;
    SAFEARRAY *array=SafeArrayCreateVector(VT_I4,0,2);
    if (!array) return E_OUTOFMEMORY;
    HRESULT hr=write_runtime_id_base(array,hwnd);
    if (FAILED(hr)) SafeArrayDestroy(array);
    else *id=array;
    return hr;
}

HRESULT WINAPI UiaDisconnectProvider(IRawElementProviderSimple *provider)
{
    if (!provider) return E_INVALIDARG;
    HWND hwnd=get_hwnd_from_provider(provider);
    if (!hwnd) return E_INVALIDARG;
    AcquireSRWLockExclusive(&nodes_lock);
    for (struct provider_node *node=nodes;node;node=node->next)
        if (node->hwnd==hwnd) node->hwnd=NULL;
    ReleaseSRWLockExclusive(&nodes_lock);
    return S_OK;
}

/* Wine releases the temporary node and returns zero when the provider
 * thread cannot marshal an object to an accessibility client. */
static LRESULT uia_lresult_from_node(HUIANODE node)
{
    UiaNodeRelease(node);
    return 0;
}
#define create_uia_node_from_elprov(provider,out,hwnd,flags) UiaNodeFromProvider(provider,out)
#include "wine-uia-return.inc"

struct automation_id { GUID guid; int id; };
#include "wine-uia-ids.inc"

static int builtin_uia_id(enum AutomationIdentifierType type,const GUID *guid)
{
    static const struct { const struct automation_id *data; unsigned count; } tables[]={
        [AutomationIdentifierType_Property]={properties,ARRAY_SIZE(properties)},
        [AutomationIdentifierType_Pattern]={patterns,ARRAY_SIZE(patterns)},
        [AutomationIdentifierType_Event]={events,ARRAY_SIZE(events)},
        [AutomationIdentifierType_ControlType]={control_types,ARRAY_SIZE(control_types)}
    };
    if (!guid || (unsigned)type>=ARRAY_SIZE(tables)) return 0;
    unsigned lo=0,hi=tables[type].count;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        const struct automation_id *row=&tables[type].data[mid];
        const BYTE *a=(const BYTE *)guid,*b=(const BYTE *)&row->guid;
        unsigned i=0;
        while (i<sizeof(GUID) && a[i]==b[i]) ++i;
        if (i==sizeof(GUID)) return row->id;
        if (a[i]<b[i]) hi=mid;
        else lo=mid+1;
    }
    return 0;
}

#include "uia-registrar.h"

/* The guest has no out-of-process UIA event subscribers. */
BOOL WINAPI UiaClientsAreListening(void) { return FALSE; }

/* No event objects need to be marshaled while the subscriber set is empty.
 * Match Wine's provider validation even in that case. */
HRESULT WINAPI UiaRaiseAutomationEvent(IRawElementProviderSimple *provider, EVENTID id)
{
    return provider ? S_OK : E_INVALIDARG;
}

HRESULT WINAPI UiaRaiseAutomationPropertyChangedEvent(IRawElementProviderSimple *provider,
        PROPERTYID property, VARIANT old_value, VARIANT new_value)
{
    return provider ? S_OK : E_INVALIDARG;
}

HRESULT WINAPI UiaRaiseStructureChangedEvent(IRawElementProviderSimple *provider,
        enum StructureChangeType type, int *runtime_id, int length)
{
    if (length < 0 || (length && !runtime_id)) return E_INVALIDARG;
    return provider ? S_OK : E_INVALIDARG;
}

HRESULT WINAPI UiaRaiseNotificationEvent(IRawElementProviderSimple *provider,
        enum NotificationKind kind, enum NotificationProcessing processing, BSTR text, BSTR activity)
{
    return provider ? S_OK : E_INVALIDARG;
}

HRESULT WINAPI UiaRaiseTextEditTextChangedEvent(IRawElementProviderSimple *provider,
        enum TextEditChangeType type, SAFEARRAY *changes)
{
    return provider ? S_OK : E_INVALIDARG;
}
