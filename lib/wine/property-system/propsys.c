/* A standalone subset of the Windows Property System. The schema keys and
 * interface layouts come from the Windows SDK; no property handlers or COM
 * server registration are consulted. */
#define COBJMACROS
#define _PROPSYS_
#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include <limits.h>
#include <initguid.h>
#include <propsys.h>
#include <propkey.h>
#include "key-store-abi.h"
#include "numeric.h"

static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};

struct schema_entry {
    const WCHAR *name;
    const PROPERTYKEY *key;
    VARTYPE type;
    BOOL innate;
};

/* Microsoft Windows Properties schema and typeInfo (isInnate defaults false). */
static const struct schema_entry schema[]={
    {L"System.Title",&PKEY_Title,VT_LPWSTR,FALSE},
    {L"System.Author",&PKEY_Author,VT_VECTOR|VT_LPWSTR,FALSE},
    {L"System.Size",&PKEY_Size,VT_UI8,TRUE},
    {L"System.ItemNameDisplay",&PKEY_ItemNameDisplay,VT_LPWSTR,TRUE},
    {L"System.ItemTypeText",&PKEY_ItemTypeText,VT_LPWSTR,TRUE},
    {L"System.DateModified",&PKEY_DateModified,VT_FILETIME,TRUE},
};

struct property_entry {
    const struct schema_entry *property;
    PROPDESC_VIEW_FLAGS view;
};
struct description_list {
    IPropertyDescriptionList iface;
    ExecutePropertyKeyStore key_store;
    LONG refs;
    UINT count;
    struct property_entry entries[];
};
struct description {
    IPropertyDescription iface;
    LONG refs;
    struct property_entry entry;
    BOOL has_list_view;
};

static BOOL equal_iid(REFIID a,REFIID b)
{
    if (!a || !b) return FALSE;
    if (a->Data1!=b->Data1 || a->Data2!=b->Data2 || a->Data3!=b->Data3) return FALSE;
    for (UINT i=0;i<8;++i) if (a->Data4[i]!=b->Data4[i]) return FALSE;
    return TRUE;
}

static ULONG list_retain(struct description_list *obj)
{
    return InterlockedIncrement(&obj->refs);
}

static ULONG list_release(struct description_list *obj)
{
    ULONG refs=InterlockedDecrement(&obj->refs);
    if (!refs) HeapFree(GetProcessHeap(),0,obj);
    return refs;
}

static HRESULT list_query_interface(struct description_list *obj,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (equal_iid(iid,&IID_IPropertyDescriptionList) || equal_iid(iid,&unknown_id))
        *out=&obj->iface; /* Canonical IUnknown regardless of the source interface. */
    else if (equal_iid(iid,&execute_key_store_iid))
        *out=&obj->key_store;
    else return E_NOINTERFACE;
    list_retain(obj);
    return S_OK;
}

static HRESULT WINAPI list_query(IPropertyDescriptionList *iface,REFIID iid,void **out)
{ return list_query_interface((struct description_list *)iface,iid,out); }
static ULONG WINAPI list_add(IPropertyDescriptionList *iface)
{ return list_retain((struct description_list *)iface); }
static ULONG WINAPI list_drop(IPropertyDescriptionList *iface)
{ return list_release((struct description_list *)iface); }
static HRESULT WINAPI list_count(IPropertyDescriptionList *iface,UINT *out)
{
    if (!out) return E_POINTER;
    *out=((struct description_list *)iface)->count;
    return S_OK;
}

static struct description_list *list_from_key_store(ExecutePropertyKeyStore *iface)
{ return CONTAINING_RECORD(iface,struct description_list,key_store); }
static HRESULT WINAPI key_store_query(ExecutePropertyKeyStore *iface,REFIID iid,void **out)
{ return list_query_interface(list_from_key_store(iface),iid,out); }
static ULONG WINAPI key_store_add(ExecutePropertyKeyStore *iface)
{ return list_retain(list_from_key_store(iface)); }
static ULONG WINAPI key_store_drop(ExecutePropertyKeyStore *iface)
{ return list_release(list_from_key_store(iface)); }
static HRESULT WINAPI key_store_count(ExecutePropertyKeyStore *iface,INT *out)
{
    if (!out) return E_POINTER;
    *out=(INT)list_from_key_store(iface)->count;
    return S_OK;
}
static HRESULT WINAPI key_store_at(ExecutePropertyKeyStore *iface,INT index,PROPERTYKEY *out)
{
    if (!out) return E_POINTER;
    struct description_list *list=list_from_key_store(iface);
    if (index<0 || (UINT)index>=list->count) return E_INVALIDARG;
    *out=*list->entries[index].property->key;
    return S_OK;
}
/* Only the ordered read/copy behavior is implemented. The SDK projection
 * establishes the additional slots but not mutation/duplicate or
 * membership HRESULT semantics on a parsed property list. */
static HRESULT WINAPI key_store_append(ExecutePropertyKeyStore *iface,const PROPERTYKEY *key)
{ return E_NOTIMPL; }
static HRESULT WINAPI key_store_delete(ExecutePropertyKeyStore *iface,INT index)
{ return E_NOTIMPL; }
static HRESULT WINAPI key_store_contains(ExecutePropertyKeyStore *iface,const PROPERTYKEY *key)
{ return E_NOTIMPL; }
static HRESULT WINAPI key_store_remove(ExecutePropertyKeyStore *iface,const PROPERTYKEY *key)
{ return E_NOTIMPL; }

static const ExecutePropertyKeyStoreVtbl key_store_vtbl={
    key_store_query,key_store_add,key_store_drop,key_store_count,key_store_at,
    key_store_append,key_store_delete,key_store_contains,key_store_remove
};

/* The independent aggregator used by the native COMDLG32 caller starts
 * with no keys. Do not alias its controlling unknown to a parsed list: the
 * source list is a different object and its keys remain immutable. */
struct mutable_key_store {
    ExecutePropertyKeyStore iface;
    LONG refs;
    INT count,capacity;
    PROPERTYKEY *keys;
};

/* Mutations and indexed/membership reads share one short guest critical
 * section. As for other COM objects, held interface references protect
 * object lifetime independently of the data lock. */
static CRITICAL_SECTION mutable_store_lock={.LockCount=-1};

static BOOL mutable_store_has_key(const struct mutable_key_store *store,const PROPERTYKEY *key)
{
    for (INT i=0;i<store->count;++i)
        if (store->keys[i].pid==key->pid && equal_iid(&store->keys[i].fmtid,&key->fmtid))
            return TRUE;
    return FALSE;
}

static ULONG WINAPI mutable_store_add(ExecutePropertyKeyStore *iface)
{ return InterlockedIncrement(&((struct mutable_key_store *)iface)->refs); }

static ULONG WINAPI mutable_store_drop(ExecutePropertyKeyStore *iface)
{
    struct mutable_key_store *store=(struct mutable_key_store *)iface;
    ULONG refs=InterlockedDecrement(&store->refs);
    if (!refs) {
        if (store->keys) HeapFree(GetProcessHeap(),0,store->keys);
        HeapFree(GetProcessHeap(),0,store);
    }
    return refs;
}

static HRESULT WINAPI mutable_store_query(ExecutePropertyKeyStore *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_iid(iid,&execute_key_store_iid) && !equal_iid(iid,&unknown_id))
        return E_NOINTERFACE;
    mutable_store_add(iface);
    *out=iface;
    return S_OK;
}

static HRESULT WINAPI mutable_store_count(ExecutePropertyKeyStore *iface,INT *out)
{
    if (!out) return E_POINTER;
    struct mutable_key_store *store=(struct mutable_key_store *)iface;
    EnterCriticalSection(&mutable_store_lock);
    *out=store->count;
    LeaveCriticalSection(&mutable_store_lock);
    return S_OK;
}

static HRESULT WINAPI mutable_store_at(ExecutePropertyKeyStore *iface,INT index,PROPERTYKEY *out)
{
    if (!out) return E_POINTER;
    struct mutable_key_store *store=(struct mutable_key_store *)iface;
    HRESULT hr=E_INVALIDARG;
    EnterCriticalSection(&mutable_store_lock);
    if (index>=0 && index<store->count) {
        *out=store->keys[index];
        hr=S_OK;
    }
    LeaveCriticalSection(&mutable_store_lock);
    return hr;
}

static HRESULT WINAPI mutable_store_contains(ExecutePropertyKeyStore *iface,const PROPERTYKEY *key)
{
    if (!key) return E_POINTER;
    EnterCriticalSection(&mutable_store_lock);
    BOOL contained=mutable_store_has_key((struct mutable_key_store *)iface,key);
    LeaveCriticalSection(&mutable_store_lock);
    return contained ? S_OK : S_FALSE;
}

static HRESULT mutable_store_reserve(struct mutable_key_store *store)
{
    if (store->count<store->capacity) return S_OK;
    if (store->count==INT_MAX) return E_OUTOFMEMORY;
    INT capacity=store->capacity ? (store->capacity>INT_MAX/2 ? INT_MAX : 2*store->capacity) : 4;
    if ((SIZE_T)capacity>((SIZE_T)-1)/sizeof(PROPERTYKEY)) return E_OUTOFMEMORY;
#ifdef EXECUTE_PROPSYS_FIXTURE_REJECT_REALLOC
    /* A separate synthetic DLL proves reserve failure leaves owned keys
     * untouched. This path is not compiled into the normal capsule. */
    if (store->keys) return E_OUTOFMEMORY;
#endif
    SIZE_T bytes=(SIZE_T)capacity*sizeof(PROPERTYKEY);
    PROPERTYKEY *keys=store->keys ? HeapReAlloc(GetProcessHeap(),0,store->keys,bytes)
                                  : HeapAlloc(GetProcessHeap(),0,bytes);
    if (!keys) return E_OUTOFMEMORY;
    store->keys=keys;
    store->capacity=capacity;
    return S_OK;
}

static HRESULT WINAPI mutable_store_append(ExecutePropertyKeyStore *iface,const PROPERTYKEY *key)
{
    if (!key) return E_POINTER;
    struct mutable_key_store *store=(struct mutable_key_store *)iface;
    const PROPERTYKEY copy=*key;
    EnterCriticalSection(&mutable_store_lock);
    /* The observed caller queries membership first and never directly
     * appends a duplicate. Do not invent a native duplicate return code. */
    HRESULT hr=mutable_store_has_key(store,&copy) ? E_NOTIMPL : mutable_store_reserve(store);
    if (SUCCEEDED(hr)) store->keys[store->count++]=copy;
    LeaveCriticalSection(&mutable_store_lock);
    return hr;
}

static const ExecutePropertyKeyStoreVtbl mutable_store_vtbl={
    mutable_store_query,mutable_store_add,mutable_store_drop,mutable_store_count,mutable_store_at,
    mutable_store_append,key_store_delete,mutable_store_contains,key_store_remove
};

/* PROPSYS #408: the verified native caller passes (NULL,0,riid,out).
 * No initial-data ABI is assumed for other calls. */
HRESULT WINAPI create_empty_property_key_store(const void *initial,INT count,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    if (initial || count) return E_NOTIMPL;
    if (!equal_iid(iid,&execute_key_store_iid) && !equal_iid(iid,&unknown_id)) return E_NOINTERFACE;
    struct mutable_key_store *store=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*store));
    if (!store) return E_OUTOFMEMORY;
    store->iface.lpVtbl=&mutable_store_vtbl;
    store->refs=1;
    *out=&store->iface;
    return S_OK;
}

static HRESULT WINAPI description_query(IPropertyDescription *iface,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!equal_iid(iid,&IID_IPropertyDescription) && !equal_iid(iid,&unknown_id))
        return E_NOINTERFACE;
    IPropertyDescription_AddRef(iface);
    *out=iface;
    return S_OK;
}
static ULONG WINAPI description_add(IPropertyDescription *iface)
{ return InterlockedIncrement(&((struct description *)iface)->refs); }
static ULONG WINAPI description_drop(IPropertyDescription *iface)
{
    ULONG refs=InterlockedDecrement(&((struct description *)iface)->refs);
    if (!refs) HeapFree(GetProcessHeap(),0,iface);
    return refs;
}
static HRESULT WINAPI description_key(IPropertyDescription *iface,PROPERTYKEY *out)
{
    if (!out) return E_POINTER;
    *out=*((struct description *)iface)->entry.property->key;
    return S_OK;
}

typedef void *(WINAPI *task_alloc)(SIZE_T);
typedef void (WINAPI *task_free)(void *);

static FARPROC property_task_proc(const char *name)
{
    HMODULE module=GetModuleHandleW(L"combase.dll");
    FARPROC proc=module ? GetProcAddress(module,name) : NULL;
    if (proc) return proc;
    module=GetModuleHandleW(L"ole32.dll");
    return module ? GetProcAddress(module,name) : NULL;
}

static WCHAR *copy_task_string(task_alloc alloc,const WCHAR *name)
{
    if (!name) name=L"";
    SIZE_T chars=1;
    while (name[chars-1]) ++chars;
    if (chars>SIZE_MAX/sizeof(WCHAR)) return NULL;
    WCHAR *value=alloc(chars*sizeof(*value));
    if (value) for (SIZE_T i=0;i<chars;++i) value[i]=name[i];
    return value;
}

HRESULT WINAPI PropVariantToStringVectorAlloc(const PROPVARIANT *value,WCHAR ***strings,ULONG *count)
{
    if (strings) *strings=NULL;
    if (count) *count=0;
    if (!strings || !count || !value) return E_INVALIDARG;
    WCHAR *scalar;
    WCHAR **elements;
    ULONG size;
    SAFEARRAY *array=NULL;
    switch (value->vt) {
    case VT_LPWSTR:
        scalar=value->pwszVal; elements=&scalar; size=1; break;
    case VT_BSTR:
        scalar=value->bstrVal; elements=&scalar; size=1; break;
    case VT_VECTOR|VT_LPWSTR:
        elements=value->calpwstr.pElems; size=value->calpwstr.cElems; break;
    case VT_VECTOR|VT_BSTR:
        elements=value->cabstr.pElems; size=value->cabstr.cElems; break;
    case VT_ARRAY|VT_BSTR:
        array=value->parray;
        if (!array || array->cDims!=1 || !(array->fFeatures&FADF_BSTR) || array->cbElements!=sizeof(BSTR))
            return E_INVALIDARG;
        elements=NULL; size=array->rgsabound[0].cElements; break;
    default:
        return E_INVALIDARG;
    }
    if (size && !elements && !array) return E_INVALIDARG;
    task_alloc alloc=(task_alloc)property_task_proc("CoTaskMemAlloc");
    task_free release=(task_free)property_task_proc("CoTaskMemFree");
    if ((!alloc || !release) && LoadLibraryW(L"combase.dll")) {
        alloc=(task_alloc)property_task_proc("CoTaskMemAlloc");
        release=(task_free)property_task_proc("CoTaskMemFree");
    }
    if (!alloc || !release) return E_NOTIMPL;
    HRESULT (WINAPI *array_element)(SAFEARRAY *,LONG *,void *)=NULL;
    void (WINAPI *bstr_free)(BSTR)=NULL;
    if (array && size) {
        if (size>LONG_MAX) return E_INVALIDARG;
        HMODULE oleaut=GetModuleHandleW(L"oleaut32.dll");
        if (!oleaut) oleaut=LoadLibraryW(L"oleaut32.dll");
        if (oleaut) {
            array_element=(void *)GetProcAddress(oleaut,"SafeArrayGetElement");
            bstr_free=(void *)GetProcAddress(oleaut,"SysFreeString");
        }
        if (!array_element || !bstr_free) return E_NOTIMPL;
    }
    WCHAR **result=alloc((SIZE_T)size*sizeof(*result));
    if (!result) return E_OUTOFMEMORY;
    ULONG i=0;
    HRESULT status=S_OK;
    for (;i<size;++i) {
        if (array) {
            /* Wine's PropVariantGetStringElem, like Windows, indexes at zero. */
            LONG index=i;
            BSTR element=NULL;
            status=array_element(array,&index,&element);
            if (FAILED(status)) break;
            result[i]=copy_task_string(alloc,element);
            bstr_free(element);
        } else result[i]=copy_task_string(alloc,elements[i]);
        if (!result[i]) { status=E_OUTOFMEMORY; break; }
    }
    if (FAILED(status)) {
        while (i) release(result[--i]);
        release(result);
        return status;
    }
    *strings=result;
    *count=size;
    return S_OK;
}

static HRESULT WINAPI description_name(IPropertyDescription *iface,WCHAR **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    task_alloc alloc=(task_alloc)property_task_proc("CoTaskMemAlloc");
    if (!alloc) return E_NOTIMPL;
    *out=copy_task_string(alloc,((struct description *)iface)->entry.property->name);
    return *out ? S_OK : E_OUTOFMEMORY;
}
static HRESULT WINAPI description_type(IPropertyDescription *iface,VARTYPE *out)
{
    if (!out) return E_POINTER;
    *out=((struct description *)iface)->entry.property->type;
    return S_OK;
}
static HRESULT WINAPI description_type_flags(IPropertyDescription *iface,PROPDESC_TYPE_FLAGS mask,
                                              PROPDESC_TYPE_FLAGS *out)
{
    if (!out) return E_POINTER;
    *out=0;
    if ((UINT)mask&~(UINT)PDTF_ISINNATE) return E_NOTIMPL;
    if (mask && ((struct description *)iface)->entry.property->innate) *out=PDTF_ISINNATE;
    return S_OK;
}
static HRESULT WINAPI description_view(IPropertyDescription *iface,PROPDESC_VIEW_FLAGS *out)
{
    if (!out) return E_POINTER;
    *out=PDVF_DEFAULT;
    const struct description *item=(const struct description *)iface;
    if (!item->has_list_view) return E_NOTIMPL;
    *out=item->entry.view;
    return S_OK;
}

/* Valid COM vtable entries fail honestly where this capsule has no property
 * schema metadata or handler. They do not manufacture display labels,
 * type masks, mutable values or handler results. */
#define NO_METADATA(method, ...) \
    static HRESULT WINAPI method(IPropertyDescription *iface, __VA_ARGS__) { return E_NOTIMPL; }
static HRESULT WINAPI no_string(IPropertyDescription *iface,WCHAR **out)
{
    if (out) *out=NULL;
    return E_NOTIMPL;
}
NO_METADATA(column_width, UINT *out)
NO_METADATA(display_type, PROPDESC_DISPLAYTYPE *out)
NO_METADATA(column_state, SHCOLSTATEF *out)
NO_METADATA(grouping, PROPDESC_GROUPING_RANGE *out)
NO_METADATA(relative_type, PROPDESC_RELATIVEDESCRIPTION_TYPE *out)
static HRESULT WINAPI relative_description(IPropertyDescription *iface,REFPROPVARIANT a,
                                           REFPROPVARIANT b,LPWSTR *left,LPWSTR *right)
{
    if (left) *left=NULL;
    if (right) *right=NULL;
    return E_NOTIMPL;
}
NO_METADATA(sort_description, PROPDESC_SORTDESCRIPTION *out)
static HRESULT WINAPI sort_label(IPropertyDescription *iface,BOOL descending,LPWSTR *out)
{ return no_string(iface,out); }
NO_METADATA(aggregation_type, PROPDESC_AGGREGATION_TYPE *out)
NO_METADATA(condition_type, PROPDESC_CONDITION_TYPE *type, CONDITION_OPERATION *op)
static HRESULT WINAPI enum_type_list(IPropertyDescription *iface,REFIID iid,void **out)
{
    if (out) *out=NULL;
    return E_NOTIMPL;
}
NO_METADATA(coerce, PROPVARIANT *value)
static HRESULT WINAPI format(IPropertyDescription *iface,REFPROPVARIANT value,
                             PROPDESC_FORMAT_FLAGS flags,LPWSTR *out)
{ return no_string(iface,out); }
NO_METADATA(is_canonical, REFPROPVARIANT value)
#undef NO_METADATA

static IPropertyDescriptionVtbl description_vtbl={
    description_query,description_add,description_drop,description_key,description_name,
    description_type,no_string,no_string,description_type_flags,description_view,column_width,display_type,
    column_state,grouping,relative_type,relative_description,sort_description,sort_label,aggregation_type,
    condition_type,enum_type_list,coerce,format,is_canonical
};
static HRESULT create_description(struct property_entry entry,BOOL has_view,REFIID iid,void **out)
{
    if (!equal_iid(iid,&IID_IPropertyDescription) && !equal_iid(iid,&unknown_id))
        return E_NOINTERFACE;
    struct description *item=HeapAlloc(GetProcessHeap(),0,sizeof(*item));
    if (!item) return E_OUTOFMEMORY;
    item->iface.lpVtbl=&description_vtbl;
    item->refs=1;
    item->entry=entry; /* No reference into the list allocation. */
    item->has_list_view=has_view;
    *out=&item->iface;
    return S_OK;
}

HRESULT WINAPI PSGetPropertyDescription(REFPROPERTYKEY key,REFIID iid,void **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!key || !iid) return E_INVALIDARG;
    for (UINT i=0;i<ARRAYSIZE(schema);++i) {
        const PROPERTYKEY *known=schema[i].key;
        if (known->pid==key->pid && equal_iid(&known->fmtid,&key->fmtid)) {
            struct property_entry entry={&schema[i],PDVF_DEFAULT};
            return create_description(entry,FALSE,iid,out);
        }
    }
    return TYPE_E_ELEMENTNOTFOUND;
}

static HRESULT WINAPI list_at(IPropertyDescriptionList *iface,UINT index,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct description_list *list=(struct description_list *)iface;
    if (index>=list->count) return E_INVALIDARG;
    return create_description(list->entries[index],TRUE,iid,out);
}
static IPropertyDescriptionListVtbl list_vtbl={list_query,list_add,list_drop,list_count,list_at};

#define MAX_SCHEMA_NAME 64
#define MAX_LIST_ENTRIES 64

static BOOL name_char(WCHAR c)
{
    return (c>=L'A' && c<=L'Z') || (c>=L'a' && c<=L'z') ||
           (c>=L'0' && c<=L'9') || c==L'.' || c==L'_';
}
static const struct schema_entry *lookup(const WCHAR *name,UINT length)
{
    for (UINT i=0;i<ARRAYSIZE(schema);++i) {
        UINT n=0;
        while (n<length && schema[i].name[n]==name[n]) ++n;
        if (n==length && !schema[i].name[n]) return &schema[i];
    }
    return NULL;
}
static HRESULT parse_entry(const WCHAR **input,struct property_entry *item)
{
    const WCHAR *text=*input;
    UINT flags=0;
    const UINT columns=PDVF_SHOWINPRIMARYLIST|PDVF_SHOWINSECONDARYLIST;
    for (;;) {
        UINT bit;
        switch (*text) {
        case L'0': bit=columns|PDVF_SHOWBYDEFAULT; break;
        case L'1': bit=columns; break;
        case L'2': bit=PDVF_SHOWINSECONDARYLIST; break;
        case L'-': bit=PDVF_SORTDESCENDING; break;
        case L'^': bit=PDVF_BEGINNEWGROUP; break;
        case L'/': if (flags&PDVF_CENTERALIGN) return E_INVALIDARG; bit=PDVF_RIGHTALIGN; break;
        case L'|': if (flags&PDVF_RIGHTALIGN) return E_INVALIDARG; bit=PDVF_CENTERALIGN; break;
        case L'*': bit=PDVF_SHOWONLYIFPRESENT; break;
        case L'~': bit=PDVF_HIDELABEL; break;
        case L'#': bit=PDVF_FILLAREA; break;
        case L'?': case L'<': case L'&': return E_NOTIMPL; /* Not represented by the public PDVF enum. */
        default: goto name;
        }
        if (flags&bit) return E_INVALIDARG; /* Duplicate flag or conflicting column modes. */
        flags|=bit;
        ++text;
    }
name:;
    const WCHAR *start=text;
    while (name_char(*text)) {
        if (text-start>=MAX_SCHEMA_NAME || (*text==L'.' && (text==start || text[-1]==L'.')))
            return E_INVALIDARG;
        ++text;
    }
    if (text==start || text[-1]==L'.') return E_INVALIDARG;
    if (*text==L']') return E_NOTIMPL; /* Extended tiles end-column marker. */
    if (*text && *text!=L';') return E_INVALIDARG;
    item->property=lookup(start,(UINT)(text-start));
    if (!item->property) return TYPE_E_ELEMENTNOTFOUND;
    item->view=(PROPDESC_VIEW_FLAGS)flags;
    *input=*text ? text+1 : text;
    return S_OK;
}

HRESULT WINAPI PSGetPropertyDescriptionListFromString(LPCWSTR text,REFIID iid,void **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!text || !iid) return E_INVALIDARG;
    if (!equal_iid(iid,&IID_IPropertyDescriptionList) && !equal_iid(iid,&unknown_id) &&
        !equal_iid(iid,&execute_key_store_iid)) return E_NOINTERFACE;
    if ((text[0]!=L'p' && text[0]!=L'P') || (text[1]!=L'r' && text[1]!=L'R') ||
        (text[2]!=L'o' && text[2]!=L'O') || (text[3]!=L'p' && text[3]!=L'P') ||
        text[4]!=L':' || !text[5]) return E_INVALIDARG;

    struct property_entry entries[MAX_LIST_ENTRIES];
    UINT count=0;
    for (text+=5;*text;++count) {
        if (count==ARRAYSIZE(entries)) return HRESULT_FROM_WIN32(ERROR_BUFFER_OVERFLOW);
        HRESULT hr=parse_entry(&text,&entries[count]);
        if (FAILED(hr)) return hr;
    }
    struct description_list *list=HeapAlloc(GetProcessHeap(),0,
        offsetof(struct description_list,entries)+(SIZE_T)count*sizeof(list->entries[0]));
    if (!list) return E_OUTOFMEMORY;
    list->iface.lpVtbl=&list_vtbl;
    list->key_store.lpVtbl=&key_store_vtbl;
    list->refs=1;
    list->count=count;
    for (UINT i=0;i<count;++i) list->entries[i]=entries[i];
    *out=equal_iid(iid,&execute_key_store_iid) ? (void *)&list->key_store : (void *)&list->iface;
    return S_OK;
}
