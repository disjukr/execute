#define COBJMACROS
#define _PROPSYS_
#include <windows.h>
#include <propsys.h>
#include <shellapi.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include "../../wine/property-system/key-store-abi.h"

__declspec(dllimport) HRESULT WINAPI AssocGetPropListForExt(LPCWSTR,REFPROPERTYKEY,REFIID,void **);

static const IID list_id={0x1f9fc1d0,0xc39b,0x4b26,{0x81,0x7f,0x01,0x19,0x67,0xd3,0x44,0x0e}};
static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const PROPERTYKEY preview={ {0xc9944a21,0xa406,0x48fe,{0x82,0x25,0xae,0xc7,0xe2,0x4c,0x21,0x1b}},8 };
static const PROPERTYKEY unknown_preview={ {0xc9944a21,0xa406,0x48fe,{0x82,0x25,0xae,0xc7,0xe2,0x4c,0x21,0x1c}},8 };
static const PROPERTYKEY title={ {0xf29f85e0,0x4ff9,0x1068,{0xab,0x91,0x08,0x00,0x2b,0x27,0xb3,0xd9}},2 };
static const PROPERTYKEY size={ {0xb725f130,0x47ef,0x101a,{0xa5,0xf1,0x02,0x60,0x8c,0x9e,0xeb,0xac}},12 };
static const IID description_id={0x6f79d558,0x3e96,0x4549,{0xa1,0xd1,0x7d,0x75,0xd2,0x28,0x88,0x14}};
static const PROPERTYKEY author={ {0xf29f85e0,0x4ff9,0x1068,{0xab,0x91,0x08,0x00,0x2b,0x27,0xb3,0xd9}},4 };
static const PROPERTYKEY modified={ {0xb725f130,0x47ef,0x101a,{0xa5,0xf1,0x02,0x60,0x8c,0x9e,0xeb,0xac}},14 };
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
    ExecutePropertyKeyStore *out=(void *)1;
    return AssocGetPropListForExt(name,key,&execute_key_store_iid,(void **)&out)==expected && !out;
}

static BOOL verify(LPCWSTR name,INT count,const PROPERTYKEY *const *keys)
{
    ExecutePropertyKeyStore *store=NULL;
    IPropertyDescriptionList *list=NULL;
    IUnknown *u1=NULL,*u2=NULL;
    INT got=0;
    UINT public_count=0;
    if (AssocGetPropListForExt(name,&preview,&execute_key_store_iid,(void **)&store)!=S_OK || !store ||
        store->lpVtbl->GetKeyCount(store,&got)!=S_OK || got!=count ||
        store->lpVtbl->QueryInterface(store,&list_id,(void **)&list)!=S_OK || !list || (void *)list==(void *)store ||
        IPropertyDescriptionList_GetCount(list,&public_count)!=S_OK || public_count!=(UINT)count ||
        store->lpVtbl->QueryInterface(store,&unknown_id,(void **)&u1)!=S_OK ||
        IPropertyDescriptionList_QueryInterface(list,&unknown_id,(void **)&u2)!=S_OK ||
        !u1 || u1!=u2) return FALSE;
    for (INT i=0;i<count;++i) {
        PROPERTYKEY entry;
        if (store->lpVtbl->GetKeyAt(store,i,&entry)!=S_OK || !equal_key(&entry,keys[i])) return FALSE;
    }
    IUnknown_Release(u2);
    IUnknown_Release(u1);
    IPropertyDescriptionList_Release(list);
    return store->lpVtbl->Release(store)==0;
}

/* Replay only COMDLG32's observed ordinary association-key consumer seam:
 * read a typed #778 source, use named PSGetPropertyDescription, GetTypeFlags(2)
 * and Release, then check membership before appending each non-innate key.
 * Native special-case keys and UI behavior are outside this test. Resolve
 * these existing exports from the very same guest module #778 selected, so
 * the standalone Shell lazy/negative paths still have no Propsys import. */
static void verify_consumer(void)
{
    typedef HRESULT (WINAPI *get_description)(REFPROPERTYKEY,REFIID,void **);
    typedef HRESULT (WINAPI *new_store)(const void *,INT,REFIID,void **);
    HMODULE propsys=GetModuleHandleW(L"propsys.dll");
    if (!propsys) ExitProcess(30);
    get_description describe=(get_description)GetProcAddress(propsys,"PSGetPropertyDescription");
    if (!describe) ExitProcess(31);
    new_store create=(new_store)GetProcAddress(propsys,MAKEINTRESOURCEA(408));
    if (!create) ExitProcess(32);
    ExecutePropertyKeyStore *source=NULL,*sink=NULL;
    if (create(NULL,0,&execute_key_store_iid,(void **)&sink)!=S_OK || !sink ||
        AssocGetPropListForExt(L".consumer",&preview,&execute_key_store_iid,(void **)&source)!=S_OK ||
        !source || source==sink) ExitProcess(33);
    static const PROPERTYKEY *const ordered[]={&title,&size,&title,&author,&modified};
    static const PROPDESC_TYPE_FLAGS masks[]={0,PDTF_ISINNATE,0,0,PDTF_ISINNATE};
    static const VARTYPE types[]={VT_LPWSTR,VT_UI8,VT_LPWSTR,VT_VECTOR|VT_LPWSTR,VT_FILETIME};
    INT n=-1,added=0,duplicate=0,skipped=0;
    if (sink->lpVtbl->GetKeyCount(sink,&n)!=S_OK || n ||
        source->lpVtbl->GetKeyCount(source,&n)!=S_OK || n!=ARRAYSIZE(ordered)) ExitProcess(34);
    for (INT i=0;i<n;++i) {
        PROPERTYKEY key,returned;
        VARTYPE type=VT_EMPTY;
        IPropertyDescription *desc=NULL;
        PROPDESC_TYPE_FLAGS flags=(PROPDESC_TYPE_FLAGS)-1;
        if (source->lpVtbl->GetKeyAt(source,i,&key)!=S_OK || !equal_key(&key,ordered[i]) ||
            describe(&key,&description_id,(void **)&desc)!=S_OK || !desc ||
            IPropertyDescription_GetTypeFlags(desc,PDTF_ISINNATE,&flags)!=S_OK || flags!=masks[i] ||
            IPropertyDescription_GetPropertyType(desc,&type)!=S_OK || type!=types[i] ||
            IPropertyDescription_GetPropertyKey(desc,&returned)!=S_OK || !equal_key(&returned,&key) ||
            IPropertyDescription_Release(desc)) ExitProcess(35);
        if (flags&PDTF_ISINNATE) {
            if (sink->lpVtbl->IsKeyInStore(sink,&key)!=S_FALSE) ExitProcess(36);
            ++skipped;
            continue;
        }
        HRESULT hr=sink->lpVtbl->IsKeyInStore(sink,&key);
        if (hr==S_OK) {
            ++duplicate;
            continue;
        }
        if (hr!=S_FALSE || sink->lpVtbl->AppendKey(sink,&key)!=S_OK) ExitProcess(37);
        ++added;
        key.pid^=0xffffffffu;
        if (sink->lpVtbl->IsKeyInStore(sink,&key)!=S_FALSE ||
            sink->lpVtbl->IsKeyInStore(sink,&returned)!=S_OK) ExitProcess(38);
    }
    if (added!=2 || duplicate!=1 || skipped!=2 ||
        source->lpVtbl->AppendKey(source,&author)!=E_NOTIMPL ||
        source->lpVtbl->GetKeyCount(source,&n)!=S_OK || n!=ARRAYSIZE(ordered) ||
        source->lpVtbl->Release(source)) ExitProcess(39);

    PROPERTYKEY result;
    if (sink->lpVtbl->GetKeyCount(sink,&n)!=S_OK || n!=2 ||
        sink->lpVtbl->GetKeyAt(sink,0,&result)!=S_OK || !equal_key(&result,&title) ||
        sink->lpVtbl->GetKeyAt(sink,1,&result)!=S_OK || !equal_key(&result,&author) ||
        sink->lpVtbl->IsKeyInStore(sink,&size)!=S_FALSE ||
        sink->lpVtbl->IsKeyInStore(sink,&modified)!=S_FALSE ||
        sink->lpVtbl->Release(sink)) ExitProcess(40);
}

/* Hold a real borrowed Shell #71 pair and an independently acquired COM
 * reference while the other capsule's association APIs run in this process.
 * Resolve against the exact mapped peers, never a second COMCTL module. */
static const IID image_list_id={0x46eb5926,0x582e,0x4017,{0x9f,0xdf,0xe8,0x99,0x8d,0xaa,0x09,0x50}};
typedef BOOL (WINAPI *get_lists)(HIMAGELIST *,HIMAGELIST *);
typedef INT (WINAPI *list_count)(HIMAGELIST);
typedef BOOL (WINAPI *destroy_list)(HIMAGELIST);
typedef BOOL (WINAPI *retire_lists)(void);
struct pair_fixture {
    get_lists lists;
    list_count count;
    destroy_list destroy;
    retire_lists retire;
    HIMAGELIST large,small;
    IImageList *held;
};
static void hold_pair(struct pair_fixture *pair)
{
    typedef HRESULT (WINAPI *query_list)(HIMAGELIST,REFIID,void **);
    typedef BOOL (WINAPI *list_size)(HIMAGELIST,INT *,INT *);
    HMODULE shell=GetModuleHandleW(L"shell32.dll"),comctl=LoadLibraryW(L"comctl32.dll");
    if (!shell || !comctl || comctl!=GetModuleHandleW(L"comctl32.dll")) ExitProcess(41);
    pair->lists=(get_lists)GetProcAddress(shell,MAKEINTRESOURCEA(71));
    pair->count=(list_count)GetProcAddress(comctl,"ImageList_GetImageCount");
    pair->destroy=(destroy_list)GetProcAddress(comctl,"ImageList_Destroy");
    pair->retire=(retire_lists)GetProcAddress(shell,"ExecuteTestRetireShellImageLists");
    list_size size=(list_size)GetProcAddress(comctl,"ImageList_GetIconSize");
    query_list query=(query_list)GetProcAddress(comctl,"HIMAGELIST_QueryInterface");
    if (!pair->lists || (FARPROC)pair->lists!=GetProcAddress(shell,"Shell_GetImageLists") ||
        !pair->count || !pair->destroy || !pair->retire || !size || !query) ExitProcess(43);
    INT x,y;
    if (!pair->lists(&pair->large,&pair->small) || !pair->large || !pair->small ||
        pair->large==pair->small || pair->count(pair->large)!=2 || pair->count(pair->small)!=2 ||
        !size(pair->large,&x,&y) || x!=32 || y!=32 || !size(pair->small,&x,&y) || x!=16 || y!=16 ||
        pair->destroy(pair->large) || pair->destroy(pair->small) ||
        query(pair->small,&image_list_id,(void **)&pair->held)!=S_OK ||
        (HIMAGELIST)pair->held!=pair->small) ExitProcess(44);
}
static void release_pair(struct pair_fixture *pair)
{
    HIMAGELIST large=NULL,small=NULL;
    if (!pair->lists(&large,&small) || large!=pair->large || small!=pair->small ||
        !pair->retire() || pair->retire() || pair->count(large) || pair->count(small)!=2 ||
        pair->lists(&pair->large,&pair->small) || pair->large || pair->small ||
        pair->destroy(small) || IImageList_Release(pair->held) || pair->count(small))
        ExitProcess(45);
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
    struct pair_fixture pair;
    if (mode==L'4') {
        hold_pair(&pair);
        if (GetModuleHandleW(L"propsys.dll")) ExitProcess(46);
    }
    static const PROPERTYKEY *const three[]={&title,&size,&title};
    static const PROPERTYKEY *const size_only[]={&size};
    static const PROPERTYKEY *const title_only[]={&title};
    static const PROPERTYKEY *const type_only[]={&type_text};
    if (!verify(L".probe",3,three) || !GetModuleHandleW(L"propsys.dll")) ExitProcess(20);
    verify_consumer();
    if (!verify(L".fallback",1,size_only)) ExitProcess(21);
    if (!verify(L".legacy",1,title_only)) ExitProcess(22);
    if (!verify(L"Fixture.Direct",1,type_only)) ExitProcess(23);
    if (!verify(L".missing",1,type_only) || !verify(L"*",1,type_only)) ExitProcess(24);
    if (!failure(L".denied",&preview,HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED))) ExitProcess(25);
    if (!failure(L".corrupt",&preview,HRESULT_FROM_WIN32(ERROR_INVALID_DATA))) ExitProcess(26);
    if (!failure(L".badprog",&preview,HRESULT_FROM_WIN32(ERROR_INVALID_DATA))) ExitProcess(27);
    if (!failure(L"Fixture.Parser",&preview,TYPE_E_ELEMENTNOTFOUND)) ExitProcess(28);
    if (mode==L'4') release_pair(&pair);
    ExitProcess(42);
}
