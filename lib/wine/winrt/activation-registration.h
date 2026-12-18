/* Process-local WinRT class registrations. Wine's roapi.c leaves these
 * operations unimplemented. Never invoke an application under the list lock. */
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
    SIZE_T bytes;
    if (__builtin_mul_overflow(count,sizeof(struct guest_class_entry),&bytes) ||
        __builtin_add_overflow(bytes,sizeof(struct guest_class_registration),&bytes)) return E_OUTOFMEMORY;
    struct guest_class_registration *record=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,bytes);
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

static HRESULT resolve_activation_callback(HSTRING classid,REFIID iid,void **out,PFNGETACTIVATIONFACTORY *callback)
{
    if (out) *out=NULL;
    if (!iid || !out) return E_INVALIDARG;
    const uintptr_t explicit=explicit_apartment_state();
    HRESULT hr;
    if (!(explicit&1)) {
        if (!explicit && !guest_has_mta()) return CO_E_NOTINITIALIZED;
        hr=guest_mta_thread_hold(MTA_HOLD_IMPLICIT,!explicit);
        if (FAILED(hr)) return hr;
    }
    *callback=guest_factory_callback(classid);
    return S_OK;
}

static HRESULT query_activation_factory(PFNGETACTIVATIONFACTORY callback,HSTRING classid,REFIID iid,void **out)
{
    IActivationFactory *factory=NULL;
    HRESULT hr=callback(classid,&factory);
    if (FAILED(hr)) return hr;
    if (!factory) return E_UNEXPECTED;
    hr=IActivationFactory_QueryInterface(factory,iid,out);
    IActivationFactory_Release(factory);
    return hr;
}

HRESULT WINAPI RoActivateInstance(HSTRING classid,IInspectable **out)
{
    static const IID iid={0x00000035,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    if (!out) return E_POINTER;
    *out=NULL;
    IActivationFactory *factory=NULL;
    HRESULT hr=RoGetActivationFactory(classid,&iid,(void **) &factory);
    if (SUCCEEDED(hr)) {
        hr=IActivationFactory_ActivateInstance(factory,out);
        IActivationFactory_Release(factory);
        if (FAILED(hr)) *out=NULL;
        else if (!*out) return E_UNEXPECTED;
    }
    return hr;
}
