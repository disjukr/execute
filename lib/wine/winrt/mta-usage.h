/* Wine combase/apartment.c keeps one process MTA alive while an apartment
 * reference or any explicit usage cookie remains outstanding. */
struct guest_mta_cookie {
    struct guest_mta_cookie *next;
    ULONG_PTR id;
};

static RTL_CRITICAL_SECTION guest_mta_lock={.LockCount=-1};
static struct guest_mta_cookie *guest_mta_cookies;
static ULONG_PTR guest_mta_cookie_id;
static LONG guest_mta_holds, guest_mta_slot=FLS_OUT_OF_INDEXES;
#define MTA_HOLD_EXPLICIT 1
#define MTA_HOLD_IMPLICIT 2

HRESULT WINAPI CoIncrementMTAUsage(CO_MTA_USAGE_COOKIE *cookie)
{
    if (!cookie) return E_INVALIDARG;
    *cookie=NULL;
    struct guest_mta_cookie *record=HeapAlloc(GetProcessHeap(),0,sizeof(*record));
    if (!record) return E_OUTOFMEMORY;
    EnterCriticalSection(&guest_mta_lock);
    if (guest_mta_cookie_id==UINTPTR_MAX || guest_mta_holds==LONG_MAX) {
        LeaveCriticalSection(&guest_mta_lock);
        HeapFree(GetProcessHeap(),0,record);
        return E_OUTOFMEMORY;
    }
    record->id=++guest_mta_cookie_id;
    record->next=guest_mta_cookies;
    guest_mta_cookies=record;
    InterlockedIncrement(&guest_mta_holds);
    *cookie=(CO_MTA_USAGE_COOKIE)record->id;
    LeaveCriticalSection(&guest_mta_lock);
    return S_OK;
}

HRESULT WINAPI CoDecrementMTAUsage(CO_MTA_USAGE_COOKIE cookie)
{
    EnterCriticalSection(&guest_mta_lock);
    struct guest_mta_cookie **link=&guest_mta_cookies;
    while (*link && (*link)->id!=(ULONG_PTR)cookie) link=&(*link)->next;
    struct guest_mta_cookie *record=*link;
    BOOL last=FALSE;
    if (record) {
        *link=record->next;
        last=!InterlockedDecrement(&guest_mta_holds);
    }
    LeaveCriticalSection(&guest_mta_lock);
    if (record) HeapFree(GetProcessHeap(),0,record);
    if (last) revoke_apartment_classes(0);
    return S_OK;
}

static void CALLBACK guest_drop_mta_holds(void *value)
{
    const ULONG_PTR holds=(ULONG_PTR)value;
    LONG count=!!(holds&MTA_HOLD_EXPLICIT)+!!(holds&MTA_HOLD_IMPLICIT);
    if (count && InterlockedExchangeAdd(&guest_mta_holds,-count)==count)
        revoke_apartment_classes(0);
}

static DWORD guest_mta_thread_slot(BOOL create)
{
    DWORD slot=InterlockedCompareExchange(&guest_mta_slot,FLS_OUT_OF_INDEXES,FLS_OUT_OF_INDEXES);
    if (slot==FLS_OUT_OF_INDEXES && create) {
        const DWORD candidate=FlsAlloc(guest_drop_mta_holds);
        if (candidate==FLS_OUT_OF_INDEXES) return candidate;
        slot=InterlockedCompareExchange(&guest_mta_slot,candidate,FLS_OUT_OF_INDEXES);
        if (slot==FLS_OUT_OF_INDEXES) return candidate;
        FlsFree(candidate);
    }
    return slot;
}

static HRESULT guest_mta_thread_hold(ULONG_PTR add,BOOL require_mta)
{
    DWORD slot=guest_mta_thread_slot(TRUE);
    if (slot==FLS_OUT_OF_INDEXES) return E_OUTOFMEMORY;
    const ULONG_PTR holds=(ULONG_PTR)FlsGetValue(slot);
    if (holds&add) return S_OK;
    EnterCriticalSection(&guest_mta_lock);
    HRESULT status=S_OK;
    if (require_mta && !guest_mta_holds) status=CO_E_NOTINITIALIZED;
    else if (guest_mta_holds==LONG_MAX || !FlsSetValue(slot,(void *)(holds|add))) status=E_OUTOFMEMORY;
    else InterlockedIncrement(&guest_mta_holds);
    LeaveCriticalSection(&guest_mta_lock);
    return status;
}

static void guest_clear_mta_thread_holds(ULONG_PTR mask)
{
    const DWORD slot=guest_mta_thread_slot(FALSE);
    if (slot!=FLS_OUT_OF_INDEXES) {
        const ULONG_PTR holds=(ULONG_PTR)FlsGetValue(slot);
        if ((holds&mask) && FlsSetValue(slot,(void *)(holds&~mask))) guest_drop_mta_holds((void *)(holds&mask));
    }
}

static BOOL guest_has_mta(void)
{
    return InterlockedCompareExchange(&guest_mta_holds,0,0)!=0;
}
