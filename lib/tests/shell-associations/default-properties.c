/* An actual guest caller-owned typed in-memory IPropertyStore. No host COM,
 * filesystem store, or fake success from the Shell implementation. */
#define COBJMACROS
#ifdef EXECUTE_TEST_VARIANT_CLEAR
#define _OLE32_
#endif
#include <windows.h>
#include <propsys.h>
#include <shellapi.h>

#ifdef EXECUTE_TEST_VARIANT_CLEAR
/* Exact resource ownership operations exercised below; not a complete
 * PropVariantClear implementation and never installed in the runtime. */
HRESULT WINAPI PropVariantClear(PROPVARIANT *value)
{
    if (!value) return E_INVALIDARG;
    switch (value->vt) {
    case VT_EMPTY:
    case VT_FILETIME:
        break;
    case VT_UNKNOWN:
        if (value->punkVal) IUnknown_Release(value->punkVal);
        break;
    default:
        return DISP_E_BADVARTYPE;
    }
    value->vt=VT_EMPTY;
    return S_OK;
}
#else
__declspec(dllimport) HRESULT WINAPI SHAddDefaultPropertiesByExt(LPCWSTR,IPropertyStore *);

static const IID iid_iunknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID iid_store={0x886d8eeb,0x8cf2,0x4446,{0x8d,0x02,0xcd,0xba,0x1d,0xbd,0xcf,0x99}};
static const PROPERTYKEY props[]={
    { {0xf29f85e0,0x4ff9,0x1068,{0xab,0x91,0x08,0x00,0x2b,0x27,0xb3,0xd9}},12 },
    { {0x14b81da1,0x0135,0x4d31,{0x96,0xd9,0x6c,0xbf,0xc9,0x67,0x1a,0x99}},36867 },
};
static BOOL equal(const void *a,const void *b,UINT size)
{
    for (UINT i=0;i<size;++i) if (((const BYTE *)a)[i]!=((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}
static BOOL element(REFPROPERTYKEY key,UINT *index)
{
    for (UINT i=0;i<ARRAYSIZE(props);++i)
        if (equal(key,&props[i],sizeof(*key))) { *index=i; return TRUE; }
    return FALSE;
}
struct owned_value { IUnknown iface; ULONG refs,releases; };
static ULONG WINAPI value_add(IUnknown *i) { return ++((struct owned_value *)i)->refs; }
static ULONG WINAPI value_release(IUnknown *i)
{
    struct owned_value *value=(struct owned_value *)i;
    ++value->releases;
    return --value->refs;
}
static HRESULT WINAPI value_query(IUnknown *i,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid || !equal(iid,&iid_iunknown,sizeof(*iid))) return E_NOINTERFACE;
    value_add(i);
    *out=i;
    return S_OK;
}
static IUnknownVtbl value_vtbl={value_query,value_add,value_release};

struct typed_store {
    IPropertyStore iface;
    PROPVARIANT values[ARRAYSIZE(props)];
    UINT gets,sets,commits;
    ULONG refs;
    HRESULT get_error,set_error;
};
static ULONG WINAPI add(IPropertyStore *i) { return ++((struct typed_store *)i)->refs; }
static ULONG WINAPI release(IPropertyStore *i) { return --((struct typed_store *)i)->refs; }
static HRESULT WINAPI query(IPropertyStore *i,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid || (!equal(iid,&iid_iunknown,sizeof(*iid)) && !equal(iid,&iid_store,sizeof(*iid)))) return E_NOINTERFACE;
    add(i);
    *out=i;
    return S_OK;
}
static HRESULT WINAPI count(IPropertyStore *i,DWORD *out)
{
    if (!out) return E_POINTER;
    *out=ARRAYSIZE(props);
    return S_OK;
}
static HRESULT WINAPI at(IPropertyStore *i,DWORD index,PROPERTYKEY *out)
{
    if (!out) return E_POINTER;
    if (index>=ARRAYSIZE(props)) return E_INVALIDARG;
    *out=props[index];
    return S_OK;
}
static HRESULT WINAPI get(IPropertyStore *i,REFPROPERTYKEY key,PROPVARIANT *out)
{
    struct typed_store *store=(struct typed_store *)i;
    UINT at;
    if (!out || !element(key,&at)) return E_INVALIDARG;
    ++store->gets;
    if (FAILED(store->get_error)) return store->get_error;
    *out=store->values[at];
    if (out->vt==VT_UNKNOWN) IUnknown_AddRef(out->punkVal);
    return S_OK;
}
static HRESULT WINAPI set(IPropertyStore *i,REFPROPERTYKEY key,REFPROPVARIANT value)
{
    struct typed_store *store=(struct typed_store *)i;
    UINT at;
    if (!element(key,&at) || !value || value->vt!=VT_FILETIME) return E_INVALIDARG;
    ++store->sets;
    if (FAILED(store->set_error)) return store->set_error;
    if (store->values[at].vt!=VT_EMPTY) return E_UNEXPECTED;
    store->values[at]=*value;
    return S_OK;
}
static HRESULT WINAPI commit(IPropertyStore *i)
{
    ++((struct typed_store *)i)->commits;
    return E_ACCESSDENIED;
}
static IPropertyStoreVtbl store_vtbl={query,add,release,count,at,get,set,commit};

static void reset(struct typed_store *store)
{
    struct typed_store clean={0};
    clean.iface.lpVtbl=&store_vtbl;
    clean.refs=1;
    *store=clean;
}
static BOOL digits(LPCWSTR str,ULONGLONG *result)
{
    *result=0;
    if (!str || !*str) return FALSE;
    while (*str) {
        if (*str<L'0' || *str>L'9' || *result>1800000000000000000ULL) return FALSE;
        *result=10*(*result)+(UINT)(*str++-L'0');
    }
    return TRUE;
}
static BOOL exact_type(const PROPVARIANT *var,ULONGLONG first,ULONGLONG last)
{
    const ULONGLONG ft=((ULONGLONG)var->filetime.dwHighDateTime<<32)|var->filetime.dwLowDateTime;
    return var->vt==VT_FILETIME && ft>=first && ft<=last && ft%10000==0;
}
static BOOL untouched(const struct typed_store *store)
{
    return !store->gets && !store->sets && !store->commits && store->refs==1;
}

void start(void)
{
    INT argc=0;
    WCHAR **argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    ULONGLONG first,last;
    if (!argv || argc!=4 || !digits(argv[2],&first) || !digits(argv[3],&last) || first>last) ExitProcess(1);
    const WCHAR mode=argv[1][0];
    if (LocalFree(argv)) ExitProcess(2);
    struct typed_store store;
    reset(&store);
    if (SHAddDefaultPropertiesByExt(L"no-dot",&store.iface)!=E_INVALIDARG ||
        SHAddDefaultPropertiesByExt(L".\\Bad",&store.iface)!=E_INVALIDARG ||
        SHAddDefaultPropertiesByExt(L".dates",NULL)!=E_INVALIDARG || !untouched(&store)) ExitProcess(3);
    if (mode==L'3') {
        if (SHAddDefaultPropertiesByExt(L".missing",&store.iface)!=HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION) ||
            !untouched(&store)) ExitProcess(4);
        ExitProcess(42);
    }
    if (mode!=L'0' && !LoadLibraryW(L"combase.dll")) ExitProcess(5);
    if (mode==L'0' || mode==L'2') {
        if (SHAddDefaultPropertiesByExt(L".dates",&store.iface)!=HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND) ||
            !untouched(&store)) ExitProcess(6);
        ExitProcess(42);
    }
    if (SHAddDefaultPropertiesByExt(L".mixed",&store.iface)!=E_NOTIMPL ||
        SHAddDefaultPropertiesByExt(L".malformed",&store.iface)!=E_INVALIDARG ||
        SHAddDefaultPropertiesByExt(L".denied",&store.iface)!=E_ACCESSDENIED || !untouched(&store)) ExitProcess(7);
    if (SHAddDefaultPropertiesByExt(L".dates",&store.iface)!=S_OK || store.gets!=3 || store.sets!=2 ||
        store.commits || store.refs!=1 || !exact_type(&store.values[0],first,last) ||
        !exact_type(&store.values[1],first,last)) ExitProcess(8);
    reset(&store);
    struct owned_value owned={ {&value_vtbl}, 1, 0 };
    store.values[0].vt=VT_UNKNOWN;
    store.values[0].punkVal=&owned.iface;
    if (SHAddDefaultPropertiesByExt(L".dates",&store.iface)!=S_OK || store.gets!=3 || store.sets!=1 ||
        store.commits || owned.refs!=1 || owned.releases!=2 || store.values[0].punkVal!=&owned.iface ||
        !exact_type(&store.values[1],first,last)) ExitProcess(9);
    reset(&store);
    if (SHAddDefaultPropertiesByExt(L".fallback",&store.iface)!=S_OK || store.gets!=1 || store.sets!=1 ||
        store.commits || store.values[0].vt!=VT_EMPTY || !exact_type(&store.values[1],first,last)) ExitProcess(10);
    reset(&store);
    store.get_error=STG_E_ACCESSDENIED;
    if (SHAddDefaultPropertiesByExt(L".dates",&store.iface)!=STG_E_ACCESSDENIED ||
        store.gets!=1 || store.sets || store.commits) ExitProcess(11);
    reset(&store);
    store.set_error=STG_E_ACCESSDENIED;
    if (SHAddDefaultPropertiesByExt(L".dates",&store.iface)!=STG_E_ACCESSDENIED ||
        store.gets!=1 || store.sets!=1 || store.commits || store.values[0].vt!=VT_EMPTY) ExitProcess(12);
    ExitProcess(42);
}
#endif
