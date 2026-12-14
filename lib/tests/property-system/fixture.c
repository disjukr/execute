#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <propsys.h>
#include <propkey.h>
#include "../../wine/property-system/key-store-abi.h"

static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID unrelated_iid={0x0c9abe01,1,2,{3,4,5,6,7,8,9,10}};
static WCHAR large[1088];

HRESULT WINAPI create_empty_property_key_store(const void *,INT,REFIID,void **);
HRESULT WINAPI PropVariantToStringVectorAlloc(const PROPVARIANT *,WCHAR ***,ULONG *);

static BOOL equal(const void *a,const void *b,SIZE_T size)
{
    const BYTE *left=a,*right=b;
    for (SIZE_T i=0;i<size;++i) if (left[i]!=right[i]) return FALSE;
    return TRUE;
}
static BOOL matches(const WCHAR *a,const WCHAR *b)
{
    if (!a || !b) return FALSE;
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
static void rejects(LPCWSTR input,REFIID iid,HRESULT expected,UINT exit)
{
    void *out=(void *)1;
    if (PSGetPropertyDescriptionListFromString(input,iid,&out)!=expected || out) ExitProcess(exit);
}

static void check_string_vector(void)
{
    HMODULE module=GetModuleHandleW(L"combase.dll");
    if (!module) return;
    void (WINAPI *release)(void *)=(void *)GetProcAddress(module,"CoTaskMemFree");
    if (!release) ExitProcess(120);
    PROPVARIANT value={0};
    WCHAR **out=(void *)1;
    ULONG count=32;
    if (PropVariantToStringVectorAlloc(&value,&out,&count)!=E_INVALIDARG || out || count) ExitProcess(121);
    WCHAR first[]=L"author 유니코드";
    WCHAR *items[]={first,L"second"};
    value.vt=VT_VECTOR|VT_LPWSTR;
    value.calpwstr.cElems=2;
    value.calpwstr.pElems=items;
    /* The fixture allocator holds one block. The first string allocation
     * must fail and release the already allocated vector. */
    if (PropVariantToStringVectorAlloc(&value,&out,&count)!=E_OUTOFMEMORY || out || count) ExitProcess(122);
    value.calpwstr.cElems=0;
    value.calpwstr.pElems=NULL;
    if (PropVariantToStringVectorAlloc(&value,&out,&count) || count || !out) ExitProcess(123);
    release(out);
}

/* Exercise the exact native COMDLG-shaped named import and type flag
 * query without invoking native COMDLG or pretending to have all metadata. */
static void check_description(BOOL allocator)
{
    static const PROPERTYKEY *const keys[]={&PKEY_Title,&PKEY_Author,&PKEY_Size,
        &PKEY_ItemNameDisplay,&PKEY_ItemTypeText,&PKEY_DateModified};
    static const VARTYPE types[]={VT_LPWSTR,VT_VECTOR|VT_LPWSTR,VT_UI8,
        VT_LPWSTR,VT_LPWSTR,VT_FILETIME};
    static const WCHAR *const names[]={L"System.Title",L"System.Author",L"System.Size",
        L"System.ItemNameDisplay",L"System.ItemTypeText",L"System.DateModified"};
    static const PROPDESC_TYPE_FLAGS flags[]={0,0,PDTF_ISINNATE,PDTF_ISINNATE,PDTF_ISINNATE,PDTF_ISINNATE};
    typedef void (WINAPI *free_fn)(void *);
    typedef unsigned (WINAPI *releases_fn)(void);
    free_fn free_name=NULL;
    releases_fn releases=NULL;
    UINT previous=0;
    if (allocator) {
        HMODULE module=GetModuleHandleW(L"combase.dll");
        free_name=(free_fn)GetProcAddress(module,"CoTaskMemFree");
        releases=(releases_fn)GetProcAddress(module,"fixtureReleases");
        if (!free_name || !releases) ExitProcess(100);
        previous=releases();
    }
    for (UINT i=0;i<ARRAYSIZE(keys);++i) {
        IPropertyDescription *description=NULL;
        PROPERTYKEY key=*keys[i];
        if (PSGetPropertyDescription(&key,&IID_IPropertyDescription,(void **)&description)!=S_OK ||
            !description) ExitProcess(101);
        key.pid^=1;
        IUnknown *identity=NULL;
        PROPERTYKEY actual;
        VARTYPE type;
        PROPDESC_TYPE_FLAGS innate=(PROPDESC_TYPE_FLAGS)-1,unsupported=innate;
        PROPDESC_VIEW_FLAGS view=(PROPDESC_VIEW_FLAGS)-1;
        if (IPropertyDescription_QueryInterface(description,&unknown_id,(void **)&identity)!=S_OK ||
            identity!=(void *)description || IUnknown_Release(identity)!=1 ||
            IPropertyDescription_GetPropertyKey(description,&actual)!=S_OK ||
            !equal(&actual,keys[i],sizeof(actual)) ||
            IPropertyDescription_GetPropertyType(description,&type)!=S_OK || type!=types[i] ||
            IPropertyDescription_GetTypeFlags(description,PDTF_ISINNATE,&innate)!=S_OK ||
            innate!=flags[i] || IPropertyDescription_GetTypeFlags(description,0,&innate)!=S_OK || innate ||
            IPropertyDescription_GetTypeFlags(description,PDTF_ISINNATE,NULL)!=E_POINTER ||
            IPropertyDescription_GetTypeFlags(description,PDTF_ISINNATE|PDTF_ISGROUP,&unsupported)!=E_NOTIMPL ||
            unsupported || IPropertyDescription_GetViewFlags(description,&view)!=E_NOTIMPL || view)
            ExitProcess(102+i);
        PWSTR name=(void *)1;
        if (IPropertyDescription_GetCanonicalName(description,&name)!=(allocator ? S_OK : E_NOTIMPL) ||
            (allocator ? !matches(name,names[i]) : !!name) || IPropertyDescription_Release(description))
            ExitProcess(110+i);
        if (allocator) {
            if (!matches(name,names[i])) ExitProcess(120+i);
            free_name(name);
            if (releases()!=++previous) ExitProcess(126+i);
        }
    }

    PROPERTYKEY missing=PKEY_Title;
    void *out=(void *)1;
    missing.fmtid.Data4[7]^=1;
    if (PSGetPropertyDescription(&missing,&IID_IPropertyDescription,&out)!=TYPE_E_ELEMENTNOTFOUND || out)
        ExitProcess(132);
    missing=PKEY_Title;
    missing.pid=0xffffffffu;
    out=(void *)1;
    if (PSGetPropertyDescription(&missing,&IID_IPropertyDescription,&out)!=TYPE_E_ELEMENTNOTFOUND || out)
        ExitProcess(133);
    out=(void *)1;
    if (PSGetPropertyDescription(&PKEY_Title,&unrelated_iid,&out)!=E_NOINTERFACE || out ||
        PSGetPropertyDescription(&PKEY_Title,&IID_IPropertyDescription,NULL)!=E_INVALIDARG)
        ExitProcess(134);
    out=(void *)1;
    if (PSGetPropertyDescription(&PKEY_Title,NULL,&out)!=E_INVALIDARG || out) ExitProcess(135);
    out=(void *)1;
    if (PSGetPropertyDescription(NULL,&IID_IPropertyDescription,&out)!=E_INVALIDARG || out)
        ExitProcess(136);
    if (PSGetPropertyDescription(&PKEY_Title,&unknown_id,&out)!=S_OK || !out ||
        IUnknown_Release((IUnknown *)out)) ExitProcess(137);
}

HRESULT WINAPI PropVariantToInt16(const PROPVARIANT *,SHORT *);
HRESULT WINAPI PropVariantToUInt32(const PROPVARIANT *,ULONG *);
HRESULT WINAPI PropVariantToBoolean(const PROPVARIANT *,BOOL *);

void start(void)
{
    PROPVARIANT number={.vt=VT_UI4,.ulVal=65535};
    SHORT small;
    ULONG large_value;
    BOOL flag;
    if (PropVariantToUInt32(&number,&large_value)!=S_OK || large_value!=65535 ||
        PropVariantToInt16(&number,&small)!=HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW)) ExitProcess(92);
    number.vt=VT_LPWSTR;
    number.pwszVal=L"TrUe";
    if (PropVariantToBoolean(&number,&flag)!=S_OK || !flag) ExitProcess(93);
    const WCHAR *cmd=GetCommandLineW(),*end=cmd;
    while (*end) ++end;
    BOOL allocator=end>cmd && end[-1]==L'1';
    BOOL alloc_failure=end>cmd && end[-1]==L'2';
    IPropertyDescriptionList *list=NULL;
    IPropertyDescription *desc=NULL;
    void *other=NULL;
    UINT count=0;
    if (PSGetPropertyDescriptionListFromString(
        L"Prop:*System.Title;^-0/System.Size;1~#System.Author;2|System.Title;"
        L"System.DateModified;System.ItemNameDisplay;System.ItemTypeText;",
        &IID_IPropertyDescriptionList,(void **)&list)!=S_OK || !list) ExitProcess(1);
    if (IPropertyDescriptionList_GetCount(list,&count)!=S_OK || count!=7 ||
        IPropertyDescriptionList_GetCount(list,NULL)!=E_POINTER ||
        IPropertyDescriptionList_QueryInterface(list,&unknown_id,&other)!=S_OK || other!=list ||
        IPropertyDescriptionList_Release((IPropertyDescriptionList *)other)!=1) ExitProcess(2);
    ExecutePropertyKeyStore *store=NULL;
    other=(void *)1;
    if (IPropertyDescriptionList_QueryInterface(list,&execute_key_store_iid,(void **)&store)!=S_OK ||
        !store || (void *)store==(void *)list ||
        IPropertyDescriptionList_QueryInterface(list,&execute_key_store_iid,NULL)!=E_POINTER) ExitProcess(3);
    if (store->lpVtbl->QueryInterface(store,&unknown_id,&other)!=S_OK ||
        other!=(void *)list || IUnknown_Release((IUnknown *)other)!=2) ExitProcess(47);
    if (store->lpVtbl->QueryInterface(store,&IID_IPropertyDescriptionList,&other)!=S_OK ||
        other!=(void *)list || IPropertyDescriptionList_Release((IPropertyDescriptionList *)other)!=2)
        ExitProcess(48);
    if (store->lpVtbl->QueryInterface(store,&execute_key_store_iid,&other)!=S_OK || other!=(void *)store ||
        store->lpVtbl->Release((ExecutePropertyKeyStore *)other)!=2) ExitProcess(49);
    other=(void *)1;
    if (store->lpVtbl->QueryInterface(store,&unrelated_iid,&other)!=E_NOINTERFACE || other ||
        store->lpVtbl->QueryInterface(store,&unknown_id,NULL)!=E_POINTER ||
        store->lpVtbl->AddRef(store)!=3 || store->lpVtbl->Release(store)!=2) ExitProcess(50);
    other=(void *)1;
    if (IPropertyDescriptionList_GetAt(list,7,&IID_IPropertyDescription,&other)!=E_INVALIDARG || other)
        ExitProcess(4);
    other=(void *)1;
    if (IPropertyDescriptionList_GetAt(list,0,&IID_IPropertyDescriptionList,&other)!=E_NOINTERFACE || other ||
        IPropertyDescriptionList_GetAt(list,0,&IID_IPropertyDescription,NULL)!=E_POINTER) ExitProcess(5);

    static const PROPERTYKEY *const keys[]={&PKEY_Title,&PKEY_Size,&PKEY_Author,&PKEY_Title,
        &PKEY_DateModified,&PKEY_ItemNameDisplay,&PKEY_ItemTypeText};
    static const VARTYPE types[]={VT_LPWSTR,VT_UI8,VT_VECTOR|VT_LPWSTR,VT_LPWSTR,
        VT_FILETIME,VT_LPWSTR,VT_LPWSTR};
    static const PROPDESC_VIEW_FLAGS views[]={PDVF_SHOWONLYIFPRESENT,
        PDVF_BEGINNEWGROUP|PDVF_SORTDESCENDING|PDVF_SHOWBYDEFAULT|PDVF_SHOWINPRIMARYLIST|
          PDVF_SHOWINSECONDARYLIST|PDVF_RIGHTALIGN,
        PDVF_SHOWINPRIMARYLIST|PDVF_SHOWINSECONDARYLIST|PDVF_HIDELABEL|PDVF_FILLAREA,
        PDVF_SHOWINSECONDARYLIST|PDVF_CENTERALIGN,PDVF_DEFAULT,PDVF_DEFAULT,PDVF_DEFAULT};
    INT key_count=0;
    if (store->lpVtbl->GetKeyCount(store,&key_count)!=S_OK || key_count!=(INT)count ||
        store->lpVtbl->GetKeyCount(store,NULL)!=E_POINTER) ExitProcess(51);
    PROPERTYKEY unused_key=PKEY_Title;
    if (store->lpVtbl->GetKeyAt(store,-1,&unused_key)!=E_INVALIDARG ||
        store->lpVtbl->GetKeyAt(store,key_count,&unused_key)!=E_INVALIDARG ||
        !equal(&unused_key,&PKEY_Title,sizeof(unused_key)) ||
        store->lpVtbl->GetKeyAt(store,0,NULL)!=E_POINTER) ExitProcess(52);
    if (store->lpVtbl->AppendKey(store,&PKEY_Title)!=E_NOTIMPL ||
        store->lpVtbl->DeleteKey(store,0)!=E_NOTIMPL ||
        store->lpVtbl->IsKeyInStore(store,&PKEY_Title)!=E_NOTIMPL ||
        store->lpVtbl->RemoveKey(store,&PKEY_Title)!=E_NOTIMPL) ExitProcess(53);
    for (UINT i=0;i<count;++i) {
        PROPERTYKEY key;
        if (store->lpVtbl->GetKeyAt(store,i,&key)!=S_OK || !equal(&key,keys[i],sizeof(key))) ExitProcess(54);
        VARTYPE type;
        PROPDESC_VIEW_FLAGS view;
        PROPDESC_TYPE_FLAGS innate;
        if (IPropertyDescriptionList_GetAt(list,i,&IID_IPropertyDescription,(void **)&desc)!=S_OK ||
            IPropertyDescription_GetPropertyKey(desc,&key)!=S_OK || !equal(&key,keys[i],sizeof(key)) ||
            IPropertyDescription_GetPropertyType(desc,&type)!=S_OK || type!=types[i] ||
            IPropertyDescription_GetViewFlags(desc,&view)!=S_OK || view!=views[i] ||
            IPropertyDescription_GetTypeFlags(desc,PDTF_ISINNATE,&innate)!=S_OK ||
            innate!=((i==1 || i>=4) ? PDTF_ISINNATE : 0) ||
            IPropertyDescription_Release(desc)!=0) ExitProcess(10+i);
    }
    if (IPropertyDescriptionList_GetAt(list,1,&unknown_id,&other)!=S_OK ||
        IUnknown_QueryInterface((IUnknown *)other,&IID_IPropertyDescription,(void **)&desc)!=S_OK ||
        other!=desc || IUnknown_Release((IUnknown *)other)!=1 ||
        IPropertyDescriptionList_Release(list)!=1) ExitProcess(17);
    if (store->lpVtbl->GetKeyCount(store,&key_count)!=S_OK || key_count!=7 ||
        store->lpVtbl->GetKeyAt(store,1,&unused_key)!=S_OK || !equal(&unused_key,&PKEY_Size,sizeof(unused_key)) ||
        store->lpVtbl->Release(store)!=0) ExitProcess(55);
    PROPERTYKEY held;
    WCHAR *name=(WCHAR *)1;
    if (IPropertyDescription_GetPropertyKey(desc,&held)!=S_OK || !equal(&held,&PKEY_Size,sizeof(held)) ||
        IPropertyDescription_GetCanonicalName(desc,NULL)!=E_POINTER ||
        IPropertyDescription_GetCanonicalName(desc,&name)!=E_NOTIMPL || name) ExitProcess(18);
    name=(WCHAR *)1;
    other=(void *)1;
    if (IPropertyDescription_GetDisplayName(desc,&name)!=E_NOTIMPL || name ||
        IPropertyDescription_QueryInterface(desc,&IID_IPropertyDescription2,&other)!=E_NOINTERFACE ||
        other) ExitProcess(45);
    if (allocator) {
        HMODULE combase=LoadLibraryW(L"combase.dll");
        typedef void (WINAPI *free_fn)(void *);
        typedef unsigned (WINAPI *releases_fn)(void);
        free_fn release=(free_fn)GetProcAddress(combase,"CoTaskMemFree");
        releases_fn releases=(releases_fn)GetProcAddress(combase,"fixtureReleases");
        if (!combase || !release || !releases || releases()) ExitProcess(19);
        if (IPropertyDescription_GetCanonicalName(desc,&name)!=S_OK || !matches(name,L"System.Size"))
            ExitProcess(20);
        WCHAR *occupied=(WCHAR *)1;
        if (IPropertyDescription_GetCanonicalName(desc,&occupied)!=E_OUTOFMEMORY || occupied) ExitProcess(21);
        if (IPropertyDescription_Release(desc)!=0 || !matches(name,L"System.Size")) ExitProcess(22);
        release(name);
        if (releases()!=1) ExitProcess(23);
    } else if (IPropertyDescription_Release(desc)!=0) ExitProcess(24);
    check_description(allocator);

    if (PSGetPropertyDescriptionListFromString(L"prop:System.Title",
        &IID_IPropertyDescriptionList,NULL)!=E_INVALIDARG) ExitProcess(25);
    rejects(NULL,&IID_IPropertyDescriptionList,E_INVALIDARG,26);
    rejects(L"prop:System.Title",NULL,E_INVALIDARG,27);
    rejects(L"prop:System.Title",&unrelated_iid,E_NOINTERFACE,28);
    rejects(L"prop:System.Title",&IID_IPropertyDescription,E_NOINTERFACE,29);
    rejects(L"System.Title",&IID_IPropertyDescriptionList,E_INVALIDARG,30);
    rejects(L"prop:",&IID_IPropertyDescriptionList,E_INVALIDARG,31);
    rejects(L"prop:System.Title;;System.Size",&IID_IPropertyDescriptionList,E_INVALIDARG,32);
    rejects(L"prop:System..Title",&IID_IPropertyDescriptionList,E_INVALIDARG,33);
    rejects(L"prop:System.Title; System.Size",&IID_IPropertyDescriptionList,E_INVALIDARG,34);
    rejects(L"prop:System.Title;System.UnknownProperty",&IID_IPropertyDescriptionList,TYPE_E_ELEMENTNOTFOUND,35);
    rejects(L"prop:?System.Title",&IID_IPropertyDescriptionList,E_NOTIMPL,36);
    rejects(L"prop:<System.Title",&IID_IPropertyDescriptionList,E_NOTIMPL,37);
    rejects(L"prop:&System.Title",&IID_IPropertyDescriptionList,E_NOTIMPL,38);
    rejects(L"prop:System.Title]",&IID_IPropertyDescriptionList,E_NOTIMPL,39);
    rejects(L"prop:01System.Title",&IID_IPropertyDescriptionList,E_INVALIDARG,40);
    rejects(L"prop:/|System.Title",&IID_IPropertyDescriptionList,E_INVALIDARG,41);

    const WCHAR *prefix=L"prop:",*entry=L"System.Title;";
    UINT n=0;
    for (UINT i=0;prefix[i];++i) large[n++]=prefix[i];
    for (UINT j=0;j<65;++j) for (UINT i=0;entry[i];++i) large[n++]=entry[i];
    large[n]=0;
    rejects(large,&IID_IPropertyDescriptionList,HRESULT_FROM_WIN32(ERROR_BUFFER_OVERFLOW),43);
    if (PSGetPropertyDescriptionListFromString(L"pRoP:System.Size",&unknown_id,&other)!=S_OK ||
        IUnknown_Release((IUnknown *)other)!=0) ExitProcess(44);
    if (PSGetPropertyDescriptionListFromString(L"prop:System.Title;System.Title;System.Size",
        &execute_key_store_iid,(void **)&store)!=S_OK || !store ||
        store->lpVtbl->GetKeyCount(store,&key_count)!=S_OK || key_count!=3 ||
        store->lpVtbl->GetKeyAt(store,1,&unused_key)!=S_OK || !equal(&unused_key,&PKEY_Title,sizeof(unused_key)))
        ExitProcess(56);
    if (store->lpVtbl->QueryInterface(store,&IID_IPropertyDescriptionList,(void **)&list)!=S_OK ||
        store->lpVtbl->Release(store)!=1 ||
        IPropertyDescriptionList_GetCount(list,&count)!=S_OK || count!=3 ||
        IPropertyDescriptionList_Release(list)!=0) ExitProcess(57);
    ExecutePropertyKeyStore *empty=NULL,*second=NULL;
    if (create_empty_property_key_store(NULL,0,&execute_key_store_iid,(void **)&empty)!=S_OK ||
        create_empty_property_key_store(NULL,0,&execute_key_store_iid,(void **)&second)!=S_OK ||
        !empty || !second || empty==second) ExitProcess(58);
    key_count=-1;
    if (empty->lpVtbl->GetKeyCount(empty,&key_count)!=S_OK || key_count ||
        empty->lpVtbl->GetKeyCount(empty,NULL)!=E_POINTER) ExitProcess(59);
    unused_key=PKEY_Size;
    if (empty->lpVtbl->GetKeyAt(empty,-1,&unused_key)!=E_INVALIDARG ||
        empty->lpVtbl->GetKeyAt(empty,0,&unused_key)!=E_INVALIDARG ||
        empty->lpVtbl->GetKeyAt(empty,0,NULL)!=E_POINTER ||
        !equal(&unused_key,&PKEY_Size,sizeof(unused_key))) ExitProcess(60);

    if (empty->lpVtbl->QueryInterface(empty,&unknown_id,&other)!=S_OK || other!=empty ||
        IUnknown_QueryInterface((IUnknown *)other,&execute_key_store_iid,(void **)&store)!=S_OK ||
        store!=empty || IUnknown_Release((IUnknown *)other)!=2 ||
        store->lpVtbl->Release(store)!=1) ExitProcess(61);
    other=(void *)1;
    if (empty->lpVtbl->QueryInterface(empty,&IID_IPropertyDescriptionList,&other)!=E_NOINTERFACE ||
        other || empty->lpVtbl->QueryInterface(empty,&unknown_id,NULL)!=E_POINTER) ExitProcess(62);
    if (empty->lpVtbl->AppendKey(empty,NULL)!=E_POINTER ||
        empty->lpVtbl->DeleteKey(empty,0)!=E_NOTIMPL ||
        empty->lpVtbl->IsKeyInStore(empty,&PKEY_Size)!=S_FALSE ||
        empty->lpVtbl->IsKeyInStore(empty,NULL)!=E_POINTER ||
        empty->lpVtbl->RemoveKey(empty,&PKEY_Size)!=E_NOTIMPL ||
        empty->lpVtbl->GetKeyCount(empty,&key_count)!=S_OK || key_count) ExitProcess(63);

    /* COMDLG32 owns a mutable sink and reads separate immutable sources
     * through their key-store QIs. Both loops check membership before
     * appending the same caller-owned PROPERTYKEY value. */
    static const WCHAR *const input[]={
        L"prop:System.Title;System.Size;System.Title",
        L"prop:System.Author;System.Size;System.DateModified;System.ItemNameDisplay;System.ItemTypeText"};
    static const PROPERTYKEY *const aggregate[]={
        &PKEY_Title,&PKEY_Size,&PKEY_Author,&PKEY_DateModified,&PKEY_ItemNameDisplay,&PKEY_ItemTypeText};
    for (UINT source=0;source<ARRAYSIZE(input);++source) {
        if (PSGetPropertyDescriptionListFromString(input[source],&IID_IPropertyDescriptionList,
              (void **)&list)!=S_OK ||
            IPropertyDescriptionList_QueryInterface(list,&execute_key_store_iid,(void **)&store)!=S_OK ||
            store==empty || store->lpVtbl->GetKeyCount(store,&key_count)!=S_OK ||
            key_count!=(source ? 5 : 3)) ExitProcess(67);
        for (INT i=0;i<key_count;++i) {
            if (store->lpVtbl->GetKeyAt(store,i,&unused_key)!=S_OK) ExitProcess(68);
            const PROPERTYKEY key=unused_key;
            if (empty->lpVtbl->IsKeyInStore(empty,&unused_key)==S_OK) continue;
            HRESULT actual=empty->lpVtbl->AppendKey(empty,&unused_key);
            BOOL expect_failure=alloc_failure && source==1 && i>=3;
            if (actual!=(expect_failure ? E_OUTOFMEMORY : S_OK)) ExitProcess(69);
            unused_key.pid^=0xffffffff;
            if (empty->lpVtbl->IsKeyInStore(empty,&key)!=(expect_failure ? S_FALSE : S_OK) ||
                empty->lpVtbl->IsKeyInStore(empty,&unused_key)!=S_FALSE) ExitProcess(70);
        }
        if (store->lpVtbl->AppendKey(store,&PKEY_ItemNameDisplay)!=E_NOTIMPL ||
            store->lpVtbl->GetKeyCount(store,&key_count)!=S_OK || key_count!=(source ? 5 : 3) ||
            store->lpVtbl->Release(store)!=1 || IPropertyDescriptionList_Release(list)!=0)
            ExitProcess(71);
    }
    if (empty->lpVtbl->GetKeyCount(empty,&key_count)!=S_OK ||
        key_count!=(alloc_failure ? 4 : ARRAYSIZE(aggregate))) ExitProcess(72);
    for (INT i=0;i<key_count;++i)
        if (empty->lpVtbl->GetKeyAt(empty,i,&unused_key)!=S_OK ||
            !equal(&unused_key,aggregate[i],sizeof(unused_key))) ExitProcess(73);
    PROPERTYKEY same_pid=PKEY_Title;
    same_pid.fmtid.Data4[7]^=0x1;
    if (empty->lpVtbl->IsKeyInStore(empty,&same_pid)!=S_FALSE ||
        empty->lpVtbl->AppendKey(empty,&PKEY_Title)!=E_NOTIMPL ||
        empty->lpVtbl->GetKeyCount(empty,&key_count)!=S_OK ||
        key_count!=(alloc_failure ? 4 : ARRAYSIZE(aggregate))) ExitProcess(74);
    if (second->lpVtbl->IsKeyInStore(second,&PKEY_Title)!=S_FALSE ||
        second->lpVtbl->AppendKey(second,&same_pid)!=S_OK ||
        second->lpVtbl->IsKeyInStore(second,&same_pid)!=S_OK ||
        second->lpVtbl->IsKeyInStore(second,&PKEY_Title)!=S_FALSE ||
        second->lpVtbl->Release(second)!=0 || empty->lpVtbl->Release(empty)!=0) ExitProcess(75);

    other=(void *)1;
    if (create_empty_property_key_store(NULL,1,&execute_key_store_iid,&other)!=E_NOTIMPL ||
        other || create_empty_property_key_store((void *)1,0,&execute_key_store_iid,&other)!=E_NOTIMPL ||
        other) ExitProcess(64);
    other=(void *)1;
    if (create_empty_property_key_store(NULL,0,&IID_IPropertyDescriptionList,&other)!=E_NOINTERFACE ||
        other || create_empty_property_key_store(NULL,0,NULL,&other)!=E_INVALIDARG || other ||
        create_empty_property_key_store(NULL,0,&execute_key_store_iid,NULL)!=E_POINTER) ExitProcess(65);
    if (create_empty_property_key_store(NULL,0,&unknown_id,&other)!=S_OK ||
        IUnknown_QueryInterface((IUnknown *)other,&execute_key_store_iid,(void **)&empty)!=S_OK ||
        other!=empty || empty->lpVtbl->Release(empty)!=1 ||
        IUnknown_Release((IUnknown *)other)!=0) ExitProcess(66);
    check_string_vector();
    ExitProcess(42);
}
