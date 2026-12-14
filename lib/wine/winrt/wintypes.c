/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define COBJMACROS
#define CONST_VTABLE
#include <windows.h>
#include <winstring.h>

#ifndef RO_E_METADATA_INVALID_TYPE_FORMAT
#define RO_E_METADATA_INVALID_TYPE_FORMAT ((HRESULT)0x80000011L)
#endif
#define TRACE(...) ((void)0)
#include "wine-ro-parse-type-name.inc"
#undef TRACE

#include <inspectable.h>
#include <roapi.h>
static const IID vector_factory={0x08c77958,0x89bf,0x5cf8,{0xa9,0xcd,0xc7,0x21,0x47,0xb9,0xb3,0xa9}};
static const IID inspectable={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
static const IID activation={0x35,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static BOOL eq(REFIID a,REFIID b) {
    if (!a || !b) return FALSE;
    for (unsigned i=0;i<sizeof(IID);i++) if (((const BYTE *)a)[i]!=((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}

static const IID agile={0x94ea2b94,0xe9cc,0x49e0,{0xc0,0xff,0xee,0x64,0xca,0x8f,0x5b,0x90}};
static int equal_string(HSTRING a,HSTRING b) {
    INT32 order;
    return SUCCEEDED(WindowsCompareStringOrdinal(a,b,&order)) && !order;
}
static void *zero_alloc(SIZE_T n,SIZE_T size) {return HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,n*size);}
static void *resize_array(void *ptr,SIZE_T size) {
    return ptr ? HeapReAlloc(GetProcessHeap(),0,ptr,size) : HeapAlloc(GetProcessHeap(),0,size);
}
static void shift(void *dst,const void *src,SIZE_T size) {
    BYTE *d=dst;
    const BYTE *s=src;
    if (d<s) for(SIZE_T i=0;i<size;i++) d[i]=s[i];
    else while(size) { --size; d[size]=s[size]; }
}
#define memmove shift
#define calloc zero_alloc
#define realloc resize_array
#define free(p) do { if(p) HeapFree(GetProcessHeap(),0,p); } while(0)
#define TRACE(...)
#define WARN(...)
#define FIXME(...)
#define IID_IUnknown unknown
#define IID_IInspectable inspectable
#define IID_IAgileObject agile
#undef IsEqualGUID
#define IsEqualGUID eq
#define IIterator_HSTRING_get_HasCurrent(p,v) ((p)->lpVtbl->get_HasCurrent(p,v))
#define IIterable_HSTRING_First(p,v) ((p)->lpVtbl->First(p,v))
#define IIterable_HSTRING_Release(p) ((p)->lpVtbl->Release(p))
#define IVectorView_HSTRING_GetAt(p,i,v) ((p)->lpVtbl->GetAt(p,i,v))
#define IVectorView_HSTRING_Release(p) ((p)->lpVtbl->Release(p))
#define IVectorView_HSTRING_GetMany(p,i,n,v,c) ((p)->lpVtbl->GetMany(p,i,n,v,c))
#define IVectorView_HSTRING_QueryInterface(p,i,v) ((p)->lpVtbl->QueryInterface(p,i,v))
#define IVector_HSTRING_Clear(p) ((p)->lpVtbl->Clear(p))
#define IVector_HSTRING_RemoveAtEnd(p) ((p)->lpVtbl->RemoveAtEnd(p))
#define IVector_HSTRING_InsertAt(p,i,v) ((p)->lpVtbl->InsertAt(p,i,v))
#define IVector_HSTRING_GetView(p,v) ((p)->lpVtbl->GetView(p,v))
#define IVector_HSTRING_Append(p,v) ((p)->lpVtbl->Append(p,v))
#include <stddef.h>
typedef struct IIterator_HSTRINGVtbl IIterator_HSTRINGVtbl;
#undef IInspectable_AddRef
static ULONG IInspectable_AddRef(void *p) {
    IInspectable *obj=p;
    return obj ? obj->lpVtbl->AddRef(obj) : 0;
}
#define IIterator_IInspectable_get_HasCurrent(p,v) ((p)->lpVtbl->get_HasCurrent(p,v))
#define IIterable_IInspectable_First(p,v) ((p)->lpVtbl->First(p,v))
#define IIterable_IInspectable_Release(p) ((p)->lpVtbl->Release(p))
#define IVectorView_IInspectable_GetAt(p,i,v) ((p)->lpVtbl->GetAt(p,i,v))
#define IVectorView_IInspectable_Release(p) ((p)->lpVtbl->Release(p))
#define IVectorView_IInspectable_GetMany(p,i,n,v,c) ((p)->lpVtbl->GetMany(p,i,n,v,c))
#define IVectorView_IInspectable_QueryInterface(p,i,v) ((p)->lpVtbl->QueryInterface(p,i,v))
#define IVector_IInspectable_Clear(p) ((p)->lpVtbl->Clear(p))
#define IVector_IInspectable_RemoveAtEnd(p) ((p)->lpVtbl->RemoveAtEnd(p))
#define IVector_IInspectable_InsertAt(p,i,v) ((p)->lpVtbl->InsertAt(p,i,v))
#define IVector_IInspectable_GetView(p,v) ((p)->lpVtbl->GetView(p,v))
#define IVector_IInspectable_Append(p,v) ((p)->lpVtbl->Append(p,v))
typedef struct IIterator_IInspectableVtbl IIterator_IInspectableVtbl;
#undef IInspectable_Release
static ULONG IInspectable_Release(IInspectable *p) { return p ? p->lpVtbl->Release(p) : 0; }
#include "wine-vector.inc"

static HRESULT collection_class_name(const WCHAR *name,HSTRING *out)
{
    UINT32 length=0;
    while (name[length]) ++length;
    return WindowsCreateString(name,length,out);
}
#define IID_IActivationFactory activation
#define IKeyValuePair_HSTRING_IInspectable_Release(p) IInspectable_Release((IInspectable *)(p))
#define IIterator_IKeyValuePair_HSTRING_IInspectable_get_HasCurrent(p,v) ((p)->lpVtbl->get_HasCurrent(p,v))
#define IIterable_IKeyValuePair_HSTRING_IInspectable_First(p,v) ((p)->lpVtbl->First(p,v))
#define IIterable_IKeyValuePair_HSTRING_IInspectable_Release(p) ((p)->lpVtbl->Release(p))
#define IMap_HSTRING_IInspectable_Release(p) ((p)->lpVtbl->Release(p))
#define IMap_HSTRING_IInspectable_Lookup(p,k,v) ((p)->lpVtbl->Lookup(p,k,v))
#define IMap_HSTRING_IInspectable_get_Size(p,v) ((p)->lpVtbl->get_Size(p,v))
#define IMap_HSTRING_IInspectable_HasKey(p,k,v) ((p)->lpVtbl->HasKey(p,k,v))
#define IMap_HSTRING_IInspectable_GetView(p,v) ((p)->lpVtbl->GetView(p,v))
#define IMap_HSTRING_IInspectable_Insert(p,k,v,r) ((p)->lpVtbl->Insert(p,k,v,r))
#define IMap_HSTRING_IInspectable_Remove(p,k) ((p)->lpVtbl->Remove(p,k))
#define IMap_HSTRING_IInspectable_Clear(p) ((p)->lpVtbl->Clear(p))
#define IMapView_HSTRING_IInspectable_QueryInterface(p,i,v) ((p)->lpVtbl->QueryInterface(p,i,v))
#define IMapView_HSTRING_IInspectable_Release(p) ((p)->lpVtbl->Release(p))
typedef struct { INT64 value; } EventRegistrationToken;
#ifndef E_CHANGED_STATE
#define E_CHANGED_STATE ((HRESULT)0x8000000c)
#endif
#define ReadNoFence64(p) __atomic_load_n((p),__ATOMIC_RELAXED)
#include "wine-map.inc"
static struct propertyset_factory map_factories[]={
    {{&propertyset_factory_vtbl},L"Windows.Foundation.Collections.PropertySet",1},
    {{&propertyset_factory_vtbl},L"Windows.Foundation.Collections.ValueSet",1},
};

static const WCHAR vector_name[]=L"Windows.Foundation.Collections.Detail.Vector";
static const void *factory,*statics;
static HRESULT WINAPI qi(void *self,REFIID iid,void **out) {
    if (!out) return E_POINTER;
    *out=NULL;
    if (eq(iid,&vector_factory)) *out=&statics;
    else if (eq(iid,&activation)||eq(iid,&inspectable)||eq(iid,&unknown)||eq(iid,&agile)) *out=&factory;
    return *out ? S_OK : E_NOINTERFACE;
}
static ULONG WINAPI add(void *self){return 2;}
static ULONG WINAPI release(void *self){return 1;}
static HRESULT WINAPI ids(void *self,ULONG *count,IID **list) {
    if (!count || !list) return E_POINTER;
    *count=0;
    if (!(*list=CoTaskMemAlloc(2*sizeof(IID)))) return E_OUTOFMEMORY;
    (*list)[0]=activation; (*list)[1]=vector_factory; *count=2;
    return S_OK;
}
static HRESULT WINAPI classname(void *self,HSTRING *name) {
    return WindowsCreateString(vector_name,ARRAYSIZE(vector_name)-1,name);
}
static HRESULT WINAPI trust(void *self,TrustLevel *level) {
    if (!level) return E_POINTER;
    *level=BaseTrust;
    return S_OK;
}
static HRESULT WINAPI unsupported(void *self){return E_NOTIMPL;}
static HRESULT WINAPI create_strings(void *self,IVector_HSTRING **out){
    if (!out) return E_POINTER;
    *out=NULL;
    return vector_hstring_create(out);
}
/* XAML's reference-vector descriptor supplies three borrowed type names
 * followed by the element and collection interface IDs. */
struct reference_vector_type {
    HSTRING names[3];
    IID element, vector, view, iterable, iterator;
};
static HRESULT WINAPI create_objects(void *self,const struct reference_vector_type *type,IVector_IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!type) return E_INVALIDARG;
    if (!eq(&type->element,&IID_IInspectable)) return E_NOTIMPL;
    const struct vector_iids ids={type->iterable,type->iterator,type->vector,type->view};
    return vector_inspectable_create(&ids,out);
}
#define BASE qi,add,release,ids,classname,trust
static const void *const factory_vt[]={BASE,unsupported};
/* Windows.Globalization uses the HSTRING vector constructor at slot 27. */
static const void *const statics_vt[]={
    BASE, [6 ... 26]=unsupported, [27]=create_strings, [28]=unsupported, [29]=unsupported, [30]=create_objects, [31]=unsupported
};
static const void *factory=factory_vt,*statics=statics_vt;
HRESULT WINAPI DllGetActivationFactory(HSTRING name,void **out){
    if(!out)return E_POINTER;
    *out=NULL;
    UINT32 len;
    const WCHAR *s=WindowsGetStringRawBuffer(name,&len);
    for (UINT i=0;i<ARRAYSIZE(map_factories);++i) {
        struct propertyset_factory *f=&map_factories[i];
        UINT32 j=0;
        while (j<len && f->name[j] && s[j]==f->name[j]) ++j;
        if (j==len && !f->name[j]) {
            *out=&f->IActivationFactory_iface;
            factory_AddRef(*out);
            return S_OK;
        }
    }
    if(len!=ARRAYSIZE(vector_name)-1)return CLASS_E_CLASSNOTAVAILABLE;
    for(UINT32 i=0;i<len;i++) if(s[i]!=vector_name[i])return CLASS_E_CLASSNOTAVAILABLE;
    *out=&factory;return S_OK;
}
