/* Process-local WinRT class registrations. Wine's roapi.c leaves these
 * operations unimplemented. Never invoke an application under the list lock. */
/* Track server references per guest process, as in Wine combase/combase.c.
 * A shutdown delay belongs to the out-of-process COM server lifecycle.
 * Only its cancellation is meaningful for a purely in-process guest. */
static LONG guest_server_refs;

ULONG WINAPI CoAddRefServerProcess(void)
{
    return InterlockedIncrement(&guest_server_refs);
}

ULONG WINAPI CoReleaseServerProcess(void)
{
    LONG count=InterlockedDecrement(&guest_server_refs);
    if (!count) CoSuspendClassObjects();
    return count;
}

HRESULT WINAPI CoRegisterServerShutdownDelay(HANDLE event,DWORD timeout)
{
    if (!!event!=!!timeout) return E_INVALIDARG;
    return event ? E_NOTIMPL : S_OK;
}

struct guest_class_entry {
    HSTRING name;
    PFNGETACTIVATIONFACTORY callback;
};
struct guest_class_registration {
    struct guest_class_registration *next;
    UINT32 count;
    struct guest_class_entry entries[];
};
static struct guest_class_registration *guest_classes;
static SRWLOCK guest_class_lock=SRWLOCK_INIT;

static void free_guest_registration(struct guest_class_registration *record)
{
    for (UINT32 i=0;i<record->count;++i) WindowsDeleteString(record->entries[i].name);
    HeapFree(GetProcessHeap(),0,record);
}

HRESULT WINAPI RoRegisterActivationFactories(HSTRING *names,PFNGETACTIVATIONFACTORY *callbacks,
                                             UINT32 count,RO_REGISTRATION_COOKIE *cookie)
{
    if (!cookie) return E_POINTER;
    *cookie=NULL;
    if (!names || !callbacks || !count) return E_INVALIDARG;
    if (!effective_apartment_state()) return CO_E_NOTINITIALIZED;
    struct guest_class_registration *record=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,
        sizeof(*record)+(SIZE_T)count*sizeof(record->entries[0]));
    if (!record) return E_OUTOFMEMORY;
    for (UINT32 i=0;i<count;++i) {
        HRESULT status=(!callbacks[i] || !WindowsGetStringLen(names[i])) ? E_INVALIDARG :
            WindowsDuplicateString(names[i],&record->entries[i].name);
        if (FAILED(status)) {
            free_guest_registration(record);
            return status;
        }
        record->entries[i].callback=callbacks[i];
        ++record->count;
    }
    AcquireSRWLockExclusive(&guest_class_lock);
    record->next=guest_classes;
    guest_classes=record;
    *cookie=(RO_REGISTRATION_COOKIE)record;
    ReleaseSRWLockExclusive(&guest_class_lock);
    return S_OK;
}

void WINAPI RoRevokeActivationFactories(RO_REGISTRATION_COOKIE cookie)
{
    if (!cookie) return;
    AcquireSRWLockExclusive(&guest_class_lock);
    struct guest_class_registration **link=&guest_classes;
    while (*link && (void *)*link!=(void *)cookie) link=&(*link)->next;
    struct guest_class_registration *record=*link;
    if (record) *link=record->next;
    ReleaseSRWLockExclusive(&guest_class_lock);
    if (record) free_guest_registration(record);
}

static PFNGETACTIVATIONFACTORY guest_factory_callback(HSTRING name)
{
    PFNGETACTIVATIONFACTORY callback=NULL;
    AcquireSRWLockShared(&guest_class_lock);
    for (struct guest_class_registration *r=guest_classes;r && !callback;r=r->next) {
        for (UINT32 i=0;i<r->count;++i) {
            INT32 order;
            if (SUCCEEDED(WindowsCompareStringOrdinal(name,r->entries[i].name,&order)) && !order) {
                callback=r->entries[i].callback;
                break;
            }
        }
    }
    ReleaseSRWLockShared(&guest_class_lock);
    return callback;
}
