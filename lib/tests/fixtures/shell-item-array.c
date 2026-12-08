#define COBJMACROS
#include <windows.h>
#include <shlobj.h>

static const GUID iid_array = {0xb63ea76d,0x1f85,0x456f,{0xa1,0x9c,0x48,0x15,0x9e,0xfa,0x85,0x8b}};
static const GUID iid_unknown = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
__declspec(dllimport) HRESULT WINAPI SHCreateShellItemArrayFromDataObject(IDataObject *,REFIID,void **);

enum medium_mode { DIRECT, WRAPPED, ANSI, BAD_TYPE, BAD_OFFSET, TRUNCATED, EMPTY, NO_FORMAT, MISSING };
static enum medium_mode mode;
static HGLOBAL last_global;
static ULONG owned;
static unsigned custom_releases, gets;

static HRESULT WINAPI release_query(IUnknown *self,REFIID id,void **out)
{
    *out=NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI release_add(IUnknown *self) { return ++owned; }
static ULONG WINAPI release_release(IUnknown *self)
{
    if (!--owned) {
        ++custom_releases;
        if (last_global && (GlobalUnlock(last_global) || GetLastError()!=ERROR_NOT_LOCKED ||
                            GlobalFree(last_global))) ExitProcess(51);
    }
    return owned;
}
static IUnknownVtbl release_vtable = {release_query,release_add,release_release};
static IUnknown custom = {&release_vtable};

static HRESULT WINAPI get_data(IDataObject *self,FORMATETC *format,STGMEDIUM *output)
{
    ++gets;
    if (format->cfFormat!=CF_HDROP || format->ptd || format->dwAspect!=DVASPECT_CONTENT ||
        format->lindex!=-1 || format->tymed!=TYMED_HGLOBAL) ExitProcess(52);
    if (mode==NO_FORMAT) return DV_E_FORMATETC;
    if (mode==BAD_TYPE) {
        output->tymed=TYMED_NULL;
        last_global=NULL;
        owned=1;
        output->pUnkForRelease=&custom;
        return S_OK;
    }

    static const WCHAR names[] = L"C:\\Tools\\日本.ExE\0C:\\Tools\0";
    static const WCHAR missing[] = L"C:\\Tools\\日本.ExE\0C:\\Tools\\missing.exe\0";
    static const WCHAR empty[] = L"\0";
    static const char ansi[] = "C:\\Tools\\ascii.txt\0C:\\Tools\0";
    const void *text = names;
    SIZE_T bytes = sizeof(names);
    if (mode==TRUNCATED) bytes-=sizeof(WCHAR);
    if (mode==MISSING) {text=missing;bytes=sizeof(missing);}
    if (mode==EMPTY) {text=empty;bytes=sizeof(empty);}
    if (mode==ANSI) {text=ansi;bytes=sizeof(ansi);}
    last_global=GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,sizeof(DROPFILES)+bytes);
    DROPFILES *drop=GlobalLock(last_global);
    if (!drop) ExitProcess(53);
    drop->pFiles=mode==BAD_OFFSET ? sizeof(*drop)-2 : sizeof(*drop);
    drop->fWide=mode!=ANSI;
    for (SIZE_T i=0;i<bytes;++i) ((BYTE *)(drop+1))[i]=((const BYTE *)text)[i];
    GlobalUnlock(last_global);
    output->tymed=TYMED_HGLOBAL;
    output->hGlobal=last_global;
    output->pUnkForRelease=NULL;
    if (mode==WRAPPED) {
        owned=1;
        output->pUnkForRelease=&custom;
    }
    return S_OK;
}
static IDataObjectVtbl data_vtable={.GetData=get_data};
static IDataObject data={&data_vtable};

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    do {if (*a!=*b++) return FALSE;} while (*a++);
    return TRUE;
}
static BOOL item_has_name(IShellItem *item,LPCWSTR expected)
{
    LPWSTR actual=NULL;
    BOOL same_path=IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&actual)==S_OK && actual && same(actual,expected);
    if (actual && !HeapFree(GetProcessHeap(),0,actual)) ExitProcess(54);
    return same_path;
}

static void acquire(enum medium_mode choice,HRESULT expected,IShellItemArray **array,UINT error)
{
    mode=choice;
    unsigned gets_before=gets, custom_before=custom_releases;
    *array=(IShellItemArray *)(UINT_PTR)1;
    HRESULT status=SHCreateShellItemArrayFromDataObject(&data,&iid_array,(void **)array);
    if (status!=expected || (*array!=NULL)!=SUCCEEDED(expected) || gets!=gets_before+1 ||
        owned || (choice!=NO_FORMAT && last_global && GlobalSize(last_global)) ||
        custom_releases!=custom_before+(choice==WRAPPED || choice==BAD_TYPE)) ExitProcess(error);
}

void start(void)
{
    IShellItemArray *array;
    LPCWSTR command=GetCommandLineW();
    while (*command) ++command;
    if (command[-1]==L'0') {
        acquire(WRAPPED,E_NOTIMPL,&array,1);
        acquire(BAD_OFFSET,DV_E_FORMATETC,&array,2);
        acquire(TRUNCATED,DV_E_FORMATETC,&array,3);
        acquire(EMPTY,DV_E_FORMATETC,&array,4);
        acquire(NO_FORMAT,DV_E_FORMATETC,&array,5);
        acquire(BAD_TYPE,DV_E_TYMED,&array,6);
        ExitProcess(42);
    }

    acquire(DIRECT,S_OK,&array,7);
    DWORD count=0;
    IUnknown *identity;
    if (IShellItemArray_QueryInterface(array,&iid_unknown,(void **)&identity)!=S_OK ||
        identity!=(IUnknown *)array || IUnknown_Release(identity)!=1 ||
        IShellItemArray_GetCount(array,&count)!=S_OK || count!=2) ExitProcess(8);

    SFGAOF mask=SFGAO_FILESYSTEM|SFGAO_FOLDER, flags=0;
    if (IShellItemArray_GetAttributes(array,SIATTRIBFLAGS_AND,mask,&flags)!=S_FALSE || flags!=SFGAO_FILESYSTEM ||
        IShellItemArray_GetAttributes(array,SIATTRIBFLAGS_OR,mask,&flags)!=S_OK || flags!=mask)
        ExitProcess(9);

    IShellItem *first=NULL, *second=(IShellItem *)(UINT_PTR)1;
    if (IShellItemArray_GetItemAt(array,0,&first)!=S_OK ||
        !item_has_name(first,L"C:\\Tools\\日本.ExE") || IShellItem_Release(first)!=1 ||
        IShellItemArray_GetItemAt(array,2,&second)!=E_FAIL || second) ExitProcess(10);

    IEnumShellItems *items=NULL,*clone=NULL;
    if (IShellItemArray_EnumItems(array,&items)!=S_OK || IShellItemArray_Release(array)!=1 ||
        IEnumShellItems_Skip(items,1)!=S_OK || IEnumShellItems_Clone(items,&clone)!=S_OK)
        ExitProcess(11);
    ULONG fetched=99;
    IShellItem *output[2]={0};
    if (IEnumShellItems_Next(items,2,output,&fetched)!=S_FALSE || fetched!=1 || output[1] ||
        !item_has_name(output[0],L"C:\\Tools") || IShellItem_Release(output[0])!=1 ||
        IEnumShellItems_Next(clone,1,&second,NULL)!=S_OK || !item_has_name(second,L"C:\\Tools") ||
        IShellItem_Release(second)!=1 || IEnumShellItems_Skip(clone,1)!=S_FALSE ||
        IEnumShellItems_Reset(clone)!=S_OK || IEnumShellItems_Next(clone,2,output,&fetched)!=S_OK || fetched!=2 ||
        !item_has_name(output[0],L"C:\\Tools\\日本.ExE") || !item_has_name(output[1],L"C:\\Tools") ||
        IShellItem_Release(output[0])!=1 || IShellItem_Release(output[1])!=1 ||
        IEnumShellItems_Release(clone)!=0 || IEnumShellItems_Release(items)!=0)
        ExitProcess(12);

    acquire(WRAPPED,S_OK,&array,13);
    if (IShellItemArray_Release(array)!=0) ExitProcess(14);
    acquire(ANSI,S_OK,&array,15);
    if (IShellItemArray_GetItemAt(array,0,&first)!=S_OK || !item_has_name(first,L"C:\\Tools\\ascii.txt") ||
        IShellItem_Release(first)!=1 || IShellItemArray_Release(array)!=0) ExitProcess(16);
    acquire(MISSING,HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND),&array,17);
    ExitProcess(42);
}
