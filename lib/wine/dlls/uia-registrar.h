/* Process-local extensions to Wine's built-in UI Automation IDs.
 * Registrations outlive the registrar instance. Multiple XAML roots
 * requesting a property by GUID must observe the same identifier. */
struct registered_id {
    struct registered_id *next;
    GUID guid;
    int id, available;
};
static struct registered_id *registered_ids[3];
static int next_id[]={31000,11000,21000};
static SRWLOCK ids_lock=SRWLOCK_INIT;

static struct registered_id *registered_id(unsigned type,REFGUID guid)
{
    for (struct registered_id *row=registered_ids[type];row;row=row->next)
        if (IsEqualGUID(&row->guid,guid)) return row;
    return NULL;
}

int WINAPI UiaLookupId(enum AutomationIdentifierType type,const GUID *guid)
{
    int id=builtin_uia_id(type,guid);
    if (id || !guid || (unsigned)type>=ARRAY_SIZE(registered_ids)) return id;
    AcquireSRWLockShared(&ids_lock);
    struct registered_id *row=registered_id(type,guid);
    if (row) id=row->id;
    ReleaseSRWLockShared(&ids_lock);
    return id;
}

static HRESULT register_id(unsigned type,REFGUID guid,int *id,int *available)
{
    if (!id) return E_POINTER;
    if ((*id=builtin_uia_id(type,guid))) {
        if (available) *available=0;
        return S_OK;
    }
    AcquireSRWLockExclusive(&ids_lock);
    struct registered_id *row=registered_id(type,guid);
    if (!row && (row=calloc(1,sizeof(*row)))) {
        row->guid=*guid;
        row->id=next_id[type]++;
        if (available) row->available=next_id[AutomationIdentifierType_Property]++;
        row->next=registered_ids[type];
        registered_ids[type]=row;
    }
    if (row) {
        *id=row->id;
        if (available) *available=row->available;
    }
    ReleaseSRWLockExclusive(&ids_lock);
    return row ? S_OK : E_OUTOFMEMORY;
}

struct registrar { IUIAutomationRegistrar iface; LONG refs; };

static ULONG WINAPI registrar_add(IUIAutomationRegistrar *self)
{
    return InterlockedIncrement(&((struct registrar *)self)->refs);
}

static ULONG WINAPI registrar_drop(IUIAutomationRegistrar *self)
{
    ULONG refs=InterlockedDecrement(&((struct registrar *)self)->refs);
    if (!refs) free(self);
    return refs;
}

static HRESULT WINAPI registrar_query(IUIAutomationRegistrar *self,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_IUIAutomationRegistrar))
        return E_NOINTERFACE;
    registrar_add(self);
    *out=self;
    return S_OK;
}

static HRESULT WINAPI register_property(IUIAutomationRegistrar *self,const struct UIAutomationPropertyInfo *info,PROPERTYID *id)
{
    if (!info || !info->pProgrammaticName) return E_INVALIDARG;
    return register_id(AutomationIdentifierType_Property,&info->guid,id,NULL);
}

static HRESULT WINAPI register_event(IUIAutomationRegistrar *self,const struct UIAutomationEventInfo *info,EVENTID *id)
{
    if (!info || !info->pProgrammaticName) return E_INVALIDARG;
    return register_id(AutomationIdentifierType_Event,&info->guid,id,NULL);
}

static HRESULT WINAPI register_pattern(IUIAutomationRegistrar *self,const struct UIAutomationPatternInfo *info,
        PATTERNID *id,PROPERTYID *available,UINT properties,PROPERTYID *props,UINT events,EVENTID *ev)
{
    if (!info || !info->pProgrammaticName || !id || !available ||
        properties<info->cProperties || events<info->cEvents ||
        (info->cProperties && (!props || !info->pProperties)) ||
        (info->cEvents && (!ev || !info->pEvents))) return E_INVALIDARG;
    HRESULT hr=register_id(AutomationIdentifierType_Pattern,&info->guid,id,available);
    for (UINT i=0;SUCCEEDED(hr) && i<info->cProperties;++i)
        hr=register_property(self,&info->pProperties[i],&props[i]);
    for (UINT i=0;SUCCEEDED(hr) && i<info->cEvents;++i)
        hr=register_event(self,&info->pEvents[i],&ev[i]);
    return hr;
}

static HRESULT WINAPI registrar_create(IClassFactory *factory,IUnknown *outer,REFIID iid,void **out)
{
    static const IUIAutomationRegistrarVtbl methods={registrar_query,registrar_add,registrar_drop,
        register_property,register_event,register_pattern};
    if (!out) return E_POINTER;
    *out=NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    struct registrar *obj=calloc(1,sizeof(*obj));
    if (!obj) return E_OUTOFMEMORY;
    obj->iface.lpVtbl=&methods;
    obj->refs=1;
    HRESULT hr=registrar_query(&obj->iface,iid,out);
    registrar_drop(&obj->iface);
    return hr;
}

static ULONG WINAPI registrar_factory_add(IClassFactory *self) { return 2; }
static ULONG WINAPI registrar_factory_drop(IClassFactory *self) { return 1; }
static HRESULT WINAPI registrar_lock(IClassFactory *self,BOOL lock) { return S_OK; }
static HRESULT WINAPI registrar_factory_query(IClassFactory *self,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!IsEqualGUID(iid,&IID_IUnknown) && !IsEqualGUID(iid,&IID_IClassFactory)) return E_NOINTERFACE;
    *out=self;
    registrar_factory_add(self);
    return S_OK;
}

HRESULT WINAPI DllGetClassObject(REFCLSID clsid,REFIID iid,void **out)
{
    static const IClassFactoryVtbl methods={registrar_factory_query,registrar_factory_add,
        registrar_factory_drop,registrar_create,registrar_lock};
    static IClassFactory factory={&methods};
    if (!out) return E_POINTER;
    *out=NULL;
    if (!IsEqualGUID(clsid,&CLSID_CUIAutomationRegistrar)) return CLASS_E_CLASSNOTAVAILABLE;
    return registrar_factory_query(&factory,iid,out);
}
