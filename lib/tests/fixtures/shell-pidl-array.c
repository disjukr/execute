#define COBJMACROS
#include <windows.h>
#include <shlobj.h>

__declspec(dllimport) PIDLIST_ABSOLUTE WINAPI SHSimpleIDListFromPath(LPCWSTR);
static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID persist_id={0x1079acfc,0x29bd,0x11d3,{0x8e,0x0d,0x00,0xc0,0x4f,0x68,0x37,0xd5}};
static const WCHAR directory[]=L"C:\\Root\\Projects";
static const WCHAR document[]=L"C:\\Root\\日本語.txt";
static const WCHAR nonexistent[]=L"C:\\Root\\Deleted.txt";

static BOOL same(const WCHAR *a,const WCHAR *b)
{
    do { if (*a!=*b++) return FALSE; } while (*a++);
    return TRUE;
}
static void expect_item(IShellItem *item,LPCWSTR path,BOOL folder,UINT code)
{
    PWSTR actual=NULL;
    SFGAOF attributes=0;
    if (IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&actual)!=S_OK || !actual ||
        !same(actual,path) || !HeapFree(GetProcessHeap(),0,actual) ||
        IShellItem_GetAttributes(item,SFGAO_FILESYSTEM|SFGAO_FOLDER,&attributes)!=(folder ? S_OK : S_FALSE) ||
        attributes!=(SFGAO_FILESYSTEM|(folder ? SFGAO_FOLDER : 0))) ExitProcess(code);

    IPersistIDList *persist=NULL;
    PIDLIST_ABSOLUTE source=NULL;
    WCHAR decoded[MAX_PATH];
    if (IShellItem_QueryInterface(item,&persist_id,(void **)&persist)!=S_OK || !persist ||
        IPersistIDList_GetIDList(persist,&source)!=S_OK || !source ||
        !SHGetPathFromIDListW(source,decoded) || !same(path,decoded)) ExitProcess(code+1);
    ILFree((PIDLIST_RELATIVE)source);
    IPersistIDList_Release(persist);
}

void start(void)
{
    IShellItemArray *array=(void *)1;
    if (SHCreateShellItemArrayFromIDLists(0,NULL,&array)!=E_INVALIDARG || array ||
        SHCreateShellItemArrayFromIDLists(1,NULL,&array)!=E_INVALIDARG || array ||
        SHCreateShellItemArrayFromIDLists(1,NULL,NULL)!=E_POINTER) ExitProcess(1);
    PIDLIST_ABSOLUTE a=SHSimpleIDListFromPath(directory);
    PIDLIST_ABSOLUTE b=SHSimpleIDListFromPath(document);
    PIDLIST_ABSOLUTE missing=SHSimpleIDListFromPath(nonexistent);
    if (!a || !b || !missing) ExitProcess(2);
    BYTE desktop[]={0,0};
    PCIDLIST_ABSOLUTE items[]={a,(PCIDLIST_ABSOLUTE)desktop,a};
    array=(void *)1;
    if (SHCreateShellItemArrayFromIDLists(2,items,&array)!=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) ||
        array) ExitProcess(3);
    items[1]=missing;
    if (SHCreateShellItemArrayFromIDLists(2,items,&array)!=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
        array) ExitProcess(4);
    items[1]=NULL;
    if (SHCreateShellItemArrayFromIDLists(2,items,&array)!=E_INVALIDARG || array) ExitProcess(5);

    items[1]=b;
    if (SHCreateShellItemArrayFromIDLists(3,items,&array)!=S_OK || !array) ExitProcess(6);
    /* Returned objects, including the enumerator, don't borrow caller memory. */
    ILFree((PIDLIST_RELATIVE)a);
    ILFree((PIDLIST_RELATIVE)b);
    ILFree((PIDLIST_RELATIVE)missing);

    DWORD count=0;
    IUnknown *identity=NULL;
    if (IShellItemArray_GetCount(array,&count)!=S_OK || count!=3 ||
        IShellItemArray_QueryInterface(array,&unknown_id,(void **)&identity)!=S_OK ||
        identity!=(IUnknown *)array) ExitProcess(7);
    IUnknown_Release(identity);
    IShellItem *middle=NULL;
    if (IShellItemArray_GetItemAt(array,1,&middle)!=S_OK || !middle) ExitProcess(8);
    expect_item(middle,document,FALSE,9);
    IShellItem_Release(middle);

    IEnumShellItems *iterator=NULL;
    if (IShellItemArray_EnumItems(array,&iterator)!=S_OK || !iterator) ExitProcess(11);
    if (IShellItemArray_Release(array)!=1) ExitProcess(12); /* held by enumerator */
    IShellItem *enumerated[4]={0};
    ULONG retrieved=0;
    if (IEnumShellItems_Next(iterator,4,enumerated,&retrieved)!=S_FALSE || retrieved!=3 ||
        !enumerated[0] || !enumerated[1] || !enumerated[2] || enumerated[3]) ExitProcess(13);
    if (IEnumShellItems_Release(iterator)!=0) ExitProcess(14);
    expect_item(enumerated[0],directory,TRUE,15);
    expect_item(enumerated[1],document,FALSE,17);
    expect_item(enumerated[2],directory,TRUE,19);
    for (UINT i=0;i<3;++i) if (IShellItem_Release(enumerated[i])!=0) ExitProcess(21);

    ExitProcess(42);
}
