/* Wine combase/combase.c registered class list, scoped to guest apartments.
 * There is no publication in the host Windows service control manager.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct registered_class {
    struct registered_class *next;
    CLSID clsid;
    DWORD apartment, context, cookie;
    IUnknown *object;
    LONG refs;
    BOOL suspended;
};

static struct registered_class *registered_classes;
static SRWLOCK registered_classes_lock = SRWLOCK_INIT;
static DWORD last_class_cookie;

static DWORD class_apartment(uintptr_t state)
{
    return state & 1 ? 0 : GetCurrentThreadId();
}

/* Keep a private reference across callbacks. Neither QI nor Release may
 * run under the list lock, since the factory can re-enter COM. */
static void release_registered_class(struct registered_class *entry)
{
    if (!InterlockedDecrement(&entry->refs)) {
        IUnknown_Release(entry->object);
        CoTaskMemFree(entry);
    }
}

static struct registered_class *find_registered_class(DWORD apt, REFCLSID id, DWORD context)
{
    for (struct registered_class *entry=registered_classes; entry; entry=entry->next)
        if (entry->apartment==apt && (entry->context & context) && agile_same_guid(id,&entry->clsid))
            return entry;
    return NULL;
}

HRESULT WINAPI CoRegisterClassObject(REFCLSID id,IUnknown *object,DWORD context,DWORD flags,DWORD *cookie)
{
    if (!cookie || !object || !id) return E_INVALIDARG;
    *cookie=0;
    uintptr_t state=effective_apartment_state();
    if (!state) return CO_E_NOTINITIALIZED;
    if (flags & REGCLS_MULTIPLEUSE) context |= CLSCTX_INPROC_SERVER;
    struct registered_class *entry=CoTaskMemAlloc(sizeof(*entry));
    if (!entry) return E_OUTOFMEMORY;
    IUnknown_AddRef(object);
    *entry=(struct registered_class){NULL,*id,class_apartment(state),context,0,object,1,!!(flags & REGCLS_SUSPENDED)};
    AcquireSRWLockExclusive(&registered_classes_lock);
    struct registered_class *previous=find_registered_class(entry->apartment,id,context);
    if (previous) {
        InterlockedIncrement(&previous->refs);
        ReleaseSRWLockExclusive(&registered_classes_lock);
        release_registered_class(entry);
        HRESULT hr=CO_E_OBJISREG;
        if (flags & REGCLS_MULTIPLEUSE)
            hr=(context & CLSCTX_LOCAL_SERVER) ? CoLockObjectExternal(previous->object,TRUE,FALSE) : S_OK;
        release_registered_class(previous);
        return hr;
    }
    if (!++last_class_cookie) ++last_class_cookie;
    entry->cookie=*cookie=last_class_cookie;
    entry->next=registered_classes;
    registered_classes=entry;
    ReleaseSRWLockExclusive(&registered_classes_lock);
    return S_OK;
}

HRESULT WINAPI CoRevokeClassObject(DWORD cookie)
{
    uintptr_t state=effective_apartment_state();
    if (!state) return CO_E_NOTINITIALIZED;
    struct registered_class **link, *entry;
    AcquireSRWLockExclusive(&registered_classes_lock);
    for (link=&registered_classes; *link && (*link)->cookie!=cookie; link=&(*link)->next) {}
    entry=*link;
    HRESULT hr=!entry ? E_INVALIDARG : entry->apartment!=class_apartment(state) ? RPC_E_WRONG_THREAD : S_OK;
    if (hr==S_OK) *link=entry->next;
    ReleaseSRWLockExclusive(&registered_classes_lock);
    if (hr==S_OK) release_registered_class(entry);
    return hr;
}

/* Suspension gates local server activation across all apartments.
 * Keep the registration and its reference alive until explicit revocation. */
static HRESULT set_class_suspension(BOOL suspend)
{
    AcquireSRWLockExclusive(&registered_classes_lock);
    for (struct registered_class *entry=registered_classes; entry; entry=entry->next)
        if (entry->context & CLSCTX_LOCAL_SERVER) entry->suspended=suspend;
    ReleaseSRWLockExclusive(&registered_classes_lock);
    return S_OK;
}

HRESULT WINAPI CoResumeClassObjects(void) { return set_class_suspension(FALSE); }
HRESULT WINAPI CoSuspendClassObjects(void) { return set_class_suspension(TRUE); }

static void revoke_apartment_classes(DWORD apt)
{
    struct registered_class *removed=NULL, *entry, **link;
    AcquireSRWLockExclusive(&registered_classes_lock);
    for (link=&registered_classes; (entry=*link);) {
        if (entry->apartment!=apt) { link=&entry->next; continue; }
        *link=entry->next;
        entry->next=removed;
        removed=entry;
    }
    ReleaseSRWLockExclusive(&registered_classes_lock);
    while ((entry=removed)) {
        removed=entry->next;
        release_registered_class(entry);
    }
}

static HRESULT query_registered_class(uintptr_t state,REFCLSID id,DWORD context,REFIID iid,void **out)
{
    if (context & CLSCTX_APPCONTAINER) return REGDB_E_CLASSNOTREG;
    AcquireSRWLockShared(&registered_classes_lock);
    struct registered_class *entry=find_registered_class(class_apartment(state),id,context);
    if (entry && entry->suspended && !(context & entry->context & ~CLSCTX_LOCAL_SERVER)) entry=NULL;
    if (entry) InterlockedIncrement(&entry->refs);
    ReleaseSRWLockShared(&registered_classes_lock);
    if (!entry) return REGDB_E_CLASSNOTREG;
    HRESULT hr=IUnknown_QueryInterface(entry->object,iid,out);
    release_registered_class(entry);
    return hr;
}
