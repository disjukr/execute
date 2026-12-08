#define COBJMACROS
#define _PROPSYS_
#include <windows.h>
#include <propsys.h>
#include <shellapi.h>

__declspec(dllimport) HRESULT WINAPI AssocGetPropListForExt(LPCWSTR,REFPROPERTYKEY,REFIID,void **);

/* Microsoft Windows SDK metadata: IPropertyKeyStore derives directly
 * from IUnknown; GetKeyCount / GetKeyAt are slots 3 and 4. */
typedef struct property_key_store property_key_store;
struct key_store_vtbl {
    HRESULT (WINAPI *query)(property_key_store *,REFIID,void **);
    ULONG (WINAPI *add)(property_key_store *);
    ULONG (WINAPI *release)(property_key_store *);
    HRESULT (WINAPI *count)(property_key_store *,INT *);
    HRESULT (WINAPI *at)(property_key_store *,INT,PROPERTYKEY *);
};
struct property_key_store { const struct key_store_vtbl *vtbl; };

static const IID key_store_id={0x75bd59aa,0xf23b,0x4963,{0xab,0xa4,0x0b,0x35,0x57,0x52,0xa9,0x1b}};
static const IID list_id={0x1f9fc1d0,0xc39b,0x4b26,{0x81,0x7f,0x01,0x19,0x67,0xd3,0x44,0x0e}};
static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const PROPERTYKEY preview={ {0xc9944a21,0xa406,0x48fe,{0x82,0x25,0xae,0xc7,0xe2,0x4c,0x21,0x1b}},8 };
static const PROPERTYKEY unknown_preview={ {0xc9944a21,0xa406,0x48fe,{0x82,0x25,0xae,0xc7,0xe2,0x4c,0x21,0x1c}},8 };
static const PROPERTYKEY title={ {0xf29f85e0,0x4ff9,0x1068,{0xab,0x91,0x08,0x00,0x2b,0x27,0xb3,0xd9}},2 };
static const PROPERTYKEY size={ {0xb725f130,0x47ef,0x101a,{0xa5,0xf1,0x02,0x60,0x8c,0x9e,0xeb,0xac}},12 };
static const PROPERTYKEY type_text={ {0xb725f130,0x47ef,0x101a,{0xa5,0xf1,0x02,0x60,0x8c,0x9e,0xeb,0xac}},4 };
_Static_assert(sizeof(PROPERTYKEY)==20, "Windows PROPERTYKEY ABI");

static BOOL equal_key(const PROPERTYKEY *a,const PROPERTYKEY *b)
{
    for (UINT i=0;i<sizeof(*a);++i)
        if (((const BYTE *)a)[i]!=((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}

static BOOL failure(LPCWSTR name,REFPROPERTYKEY key,HRESULT expected)
{
    property_key_store *out=(void *)1;
    return AssocGetPropListForExt(name,key,&key_store_id,(void **)&out)==expected && !out;
}

static BOOL verify(LPCWSTR name,INT count,const PROPERTYKEY *const *keys)
{
    property_key_store *store=NULL;
    IPropertyDescriptionList *list=NULL;
    IUnknown *u1=NULL,*u2=NULL;
    INT got=0;
    UINT public_count=0;
    if (AssocGetPropListForExt(name,&preview,&key_store_id,(void **)&store)!=S_OK || !store ||
        store->vtbl->count(store,&got)!=S_OK || got!=count ||
        store->vtbl->query(store,&list_id,(void **)&list)!=S_OK || !list || (void *)list==(void *)store ||
        IPropertyDescriptionList_GetCount(list,&public_count)!=S_OK || public_count!=(UINT)count ||
        store->vtbl->query(store,&unknown_id,(void **)&u1)!=S_OK ||
        IPropertyDescriptionList_QueryInterface(list,&unknown_id,(void **)&u2)!=S_OK ||
        !u1 || u1!=u2) return FALSE;
    for (INT i=0;i<count;++i) {
        PROPERTYKEY entry;
        if (store->vtbl->at(store,i,&entry)!=S_OK || !equal_key(&entry,keys[i])) return FALSE;
    }
    IUnknown_Release(u2);
    IUnknown_Release(u1);
    IPropertyDescriptionList_Release(list);
    return store->vtbl->release(store)==0;
}

void start(void)
{
    LPCWSTR end=GetCommandLineW();
    while (*end) ++end;
    WCHAR mode=end[-1];
    INT argc=0;
    LPWSTR *argv=CommandLineToArgvW(L"demo \"two words\"", &argc);
    if (!argv || argc!=2 || argv[1][3]!=L' ' || argv[1][9] || LocalFree(argv) ||
        GetModuleHandleW(L"propsys.dll")) ExitProcess(9);
    if (!failure(L".probe",&unknown_preview,E_FAIL) ||
        !failure(L"Hi\\Other",&preview,E_INVALIDARG) ||
        !failure(L".\\Other",&preview,E_INVALIDARG) ||
        !failure(L"",&preview,E_INVALIDARG)) ExitProcess(10);
    if (mode==L'3') {
        if (!failure(L"Fixture.BadPrefix",&preview,E_INVALIDARG) ||
            GetModuleHandleW(L"propsys.dll")) ExitProcess(13);
        if (!failure(L".probe",&preview,HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND)) ||
            GetModuleHandleW(L"propsys.dll")) ExitProcess(14);
        ExitProcess(42);
    }
    if (mode==L'2') {
        if (!failure(L".missing",&preview,HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION))) ExitProcess(11);
        ExitProcess(42);
    }
    if (mode==L'0') {
        if (!failure(L".missing",&preview,HRESULT_FROM_WIN32(ERROR_INVALID_HANDLE))) ExitProcess(12);
        ExitProcess(42);
    }
    static const PROPERTYKEY *const three[]={&title,&size,&title};
    static const PROPERTYKEY *const size_only[]={&size};
    static const PROPERTYKEY *const title_only[]={&title};
    static const PROPERTYKEY *const type_only[]={&type_text};
    if (!verify(L".probe",3,three) || !GetModuleHandleW(L"propsys.dll")) ExitProcess(20);
    if (!verify(L".fallback",1,size_only)) ExitProcess(21);
    if (!verify(L".legacy",1,title_only)) ExitProcess(22);
    if (!verify(L"Fixture.Direct",1,type_only)) ExitProcess(23);
    if (!verify(L".missing",1,type_only) || !verify(L"*",1,type_only)) ExitProcess(24);
    if (!failure(L".denied",&preview,HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED))) ExitProcess(25);
    if (!failure(L".corrupt",&preview,HRESULT_FROM_WIN32(ERROR_INVALID_DATA))) ExitProcess(26);
    if (!failure(L".badprog",&preview,HRESULT_FROM_WIN32(ERROR_INVALID_DATA))) ExitProcess(27);
    if (!failure(L"Fixture.Parser",&preview,TYPE_E_ELEMENTNOTFOUND)) ExitProcess(28);
    ExitProcess(42);
}
