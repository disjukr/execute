#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <propsys.h>
#include <propkey.h>

static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
/* Undocumented interface observed at native COMDLG32 Shell32 ordinal #778. */
static const IID private_iid={0x75bd59aa,0xf23b,0x4963,{0xab,0xa4,0x0b,0x35,0x57,0x52,0xa9,0x1b}};
static WCHAR large[1088];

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

void start(void)
{
    const WCHAR *cmd=GetCommandLineW(),*end=cmd;
    while (*end) ++end;
    BOOL allocator=end>cmd && end[-1]==L'1';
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
    other=(void *)1;
    if (IPropertyDescriptionList_QueryInterface(list,&private_iid,&other)!=E_NOINTERFACE || other ||
        IPropertyDescriptionList_QueryInterface(list,&private_iid,NULL)!=E_POINTER) ExitProcess(3);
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
    for (UINT i=0;i<count;++i) {
        PROPERTYKEY key;
        VARTYPE type;
        PROPDESC_VIEW_FLAGS view;
        if (IPropertyDescriptionList_GetAt(list,i,&IID_IPropertyDescription,(void **)&desc)!=S_OK ||
            IPropertyDescription_GetPropertyKey(desc,&key)!=S_OK || !equal(&key,keys[i],sizeof(key)) ||
            IPropertyDescription_GetPropertyType(desc,&type)!=S_OK || type!=types[i] ||
            IPropertyDescription_GetViewFlags(desc,&view)!=S_OK || view!=views[i] ||
            IPropertyDescription_Release(desc)!=0) ExitProcess(10+i);
    }
    if (IPropertyDescriptionList_GetAt(list,1,&unknown_id,&other)!=S_OK ||
        IUnknown_QueryInterface((IUnknown *)other,&IID_IPropertyDescription,(void **)&desc)!=S_OK ||
        other!=desc || IUnknown_Release((IUnknown *)other)!=1 ||
        IPropertyDescriptionList_Release(list)!=0) ExitProcess(17);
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

    if (PSGetPropertyDescriptionListFromString(L"prop:System.Title",
        &IID_IPropertyDescriptionList,NULL)!=E_INVALIDARG) ExitProcess(25);
    rejects(NULL,&IID_IPropertyDescriptionList,E_INVALIDARG,26);
    rejects(L"prop:System.Title",NULL,E_INVALIDARG,27);
    rejects(L"prop:System.Title",&private_iid,E_NOINTERFACE,28);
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
    ExitProcess(42);
}
