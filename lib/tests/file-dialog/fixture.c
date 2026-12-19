#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>

static const GUID f_unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID f_factory={1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID f_clsopen={0xdc1c5a9c,0xe88a,0x4dde,{0xa5,0xa1,0x60,0xf8,0x2a,0x20,0xae,0xf7}};
static const GUID f_clssave={0xc0b4e2f3,0xba21,0x4773,{0x8d,0xba,0x33,0x5e,0xc9,0x46,0xeb,0x8b}};
static const GUID f_dialog={0x42f85136,0xdb7e,0x439c,{0x85,0xf1,0xe4,0x07,0x5d,0x13,0x5f,0xc8}};
static const GUID f_open={0xd57c7288,0xd4ad,0x4768,{0xbe,0x02,0x9d,0x96,0x95,0x32,0xd9,0x60}};
static const GUID f_save={0x84bccd23,0x5fde,0x4cdb,{0xae,0xa4,0xaf,0x64,0xb8,0x3d,0x78,0xab}};
static const GUID f_item={0x43826d1e,0xe718,0x42ee,{0xbc,0x55,0xa1,0xe2,0x61,0xc3,0x7b,0xfe}};
static const GUID f_bad={0x1234,0,0,{0}};
static const WCHAR selected_open[]=L"C:\\Workspace\\日本.txt";
static const WCHAR selected_save[]=L"C:\\Workspace\\New.txt";
static const WCHAR existing_save[]=L"C:\\Workspace\\Existing.txt";
static const WCHAR folder[]=L"C:\\Workspace";
static const COMDLG_FILTERSPEC types[]={{L"Text documents",L"*.txt;*.md"}};

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    if (!a) return FALSE;
    do { if (*a!=*b++) return FALSE; } while (*a++);
    return TRUE;
}
static void check_text(LPWSTR value,LPCWSTR expected,UINT code)
{
    if (!same(value,expected) || !HeapFree(GetProcessHeap(),0,value)) ExitProcess(code);
}
static void check_item(IShellItem *item,LPCWSTR path,UINT code)
{
    LPWSTR actual=NULL;
    if (IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&actual)!=S_OK) ExitProcess(code);
    check_text(actual,path,code);
    SFGAOF flags;
    if (IShellItem_GetAttributes(item,SFGAO_FILESYSTEM,&flags)!=S_OK || flags!=SFGAO_FILESYSTEM)
        ExitProcess(code);
}
static IClassFactory *factory(REFCLSID cls,UINT code)
{
    IClassFactory *result=NULL;
    if (DllGetClassObject(cls,&f_factory,(void **)&result)!=S_OK || !result) ExitProcess(code);
    IUnknown *identity=NULL;
    if (IClassFactory_QueryInterface(result,&f_unknown,(void **)&identity)!=S_OK ||
        identity!=(IUnknown *)result) ExitProcess(code);
    IUnknown_Release(identity);
    return result;
}
void start(void)
{
    IUnknown *invalid=(IUnknown *)(UINT_PTR)1;
    if (DllGetClassObject(&f_bad,&f_factory,(void **)&invalid)!=CLASS_E_CLASSNOTAVAILABLE || invalid)
        ExitProcess(1);
    IClassFactory *factory_open=factory(&f_clsopen,2);
    if (IClassFactory_CreateInstance(factory_open,(IUnknown *)factory_open,&f_open,(void **)&invalid)
        !=CLASS_E_NOAGGREGATION || invalid) ExitProcess(3);
    if (IClassFactory_CreateInstance(factory_open,NULL,&f_save,(void **)&invalid)!=E_NOINTERFACE || invalid)
        ExitProcess(4);
    IFileOpenDialog *open=NULL;
    if (IClassFactory_CreateInstance(factory_open,NULL,&f_open,(void **)&open)!=S_OK || !open)
        ExitProcess(5);
    IClassFactory_Release(factory_open);
    IFileDialog *common=NULL;
    if (IFileOpenDialog_QueryInterface(open,&f_dialog,(void **)&common)!=S_OK ||
        (void *)common!=(void *)open) ExitProcess(6);
    IShellItem *item=NULL;
    if (IFileDialog_GetResult(common,&item)!=E_UNEXPECTED || item) ExitProcess(7);
    LPCWSTR cmd=GetCommandLineW();
    while (*cmd) ++cmd;
    if (cmd[-1]==L'0') {
        if (IFileDialog_Show(common,NULL)!=E_NOTIMPL || IFileDialog_GetResult(common,&item)!=E_UNEXPECTED ||
            item) ExitProcess(8);
        IFileDialog_Release(common);
        IFileOpenDialog_Release(open);
        ExitProcess(42);
    }

    UINT type_index=9;
    if (IFileDialog_SetFileTypeIndex(common,0)!=E_FAIL ||
        IFileDialog_GetFileTypeIndex(common,&type_index)!=S_OK || type_index ||
        IFileDialog_GetFileTypeIndex(common,NULL)!=E_INVALIDARG ||
        IFileDialog_SetOptions(common,FOS_ALLOWMULTISELECT)!=E_NOTIMPL ||
        IFileDialog_SetOptions(common,FOS_STRICTFILETYPES|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST)!=S_OK ||
        IFileDialog_SetFileTypes(common,1,types)!=S_OK ||
        IFileDialog_SetFileTypeIndex(common,0)!=S_OK ||
        IFileDialog_GetFileTypeIndex(common,&type_index)!=S_OK || type_index!=1 ||
        IFileDialog_SetFileTypeIndex(common,2)!=S_OK ||
        IFileDialog_GetFileTypeIndex(common,&type_index)!=S_OK || type_index!=1 ||
        IFileDialog_SetFileTypeIndex(common,1)!=S_OK ||
        IFileDialog_SetTitle(common,L"Open guest document")!=S_OK ||
        IFileDialog_SetFileName(common,L"suggestion.txt")!=S_OK ||
        IFileDialog_SetOkButtonLabel(common,L"Open file")!=S_OK ||
        IFileDialog_SetFileNameLabel(common,L"Guest file")!=S_OK) ExitProcess(9);
    if (SHCreateItemFromParsingName(folder,NULL,&f_item,(void **)&item)!=S_OK ||
        IFileDialog_SetDefaultFolder(common,item)!=S_OK) ExitProcess(10);
    IShellItem_Release(item);

    if (IFileDialog_Show(common,NULL)!=HRESULT_FROM_WIN32(ERROR_CANCELLED) ||
        IFileDialog_GetResult(common,&item)!=E_UNEXPECTED || item) ExitProcess(11);
    if (IFileDialog_Show(common,NULL)!=S_OK || IFileDialog_GetResult(common,&item)!=S_OK || !item)
        ExitProcess(12);
    check_item(item,selected_open,13);
    IShellItem *parent=NULL;
    if (IShellItem_GetParent(item,&parent)!=S_OK || !parent) ExitProcess(14);
    check_item(parent,folder,14);
    IShellItem_Release(parent);
    IShellItem_Release(item);
    LPWSTR title=NULL;
    if (IFileDialog_GetFileName(common,&title)!=S_OK) ExitProcess(15);
    check_text(title,L"日本.txt",15);
    IShellItemArray *array=NULL;
    DWORD count=0;
    if (IFileOpenDialog_GetResults(open,&array)!=S_OK || !array ||
        IShellItemArray_GetCount(array,&count)!=S_OK || count!=1 ||
        IShellItemArray_GetItemAt(array,0,&item)!=S_OK) ExitProcess(16);
    check_item(item,selected_open,16);
    IShellItem_Release(item);
    IEnumShellItems *items=NULL;
    if (IShellItemArray_EnumItems(array,&items)!=S_OK || !items ||
        IEnumShellItems_Next(items,1,&item,NULL)!=S_OK || !item) ExitProcess(17);
    check_item(item,selected_open,17);
    IShellItem_Release(item);
    if (IEnumShellItems_Next(items,1,&item,NULL)!=S_FALSE) ExitProcess(17);
    IEnumShellItems_Release(items);
    IShellItemArray_Release(array);
    if (IFileDialog_Show(common,NULL)!=HRESULT_FROM_WIN32(ERROR_INVALID_NAME) ||
        IFileDialog_GetResult(common,&item)!=E_UNEXPECTED || item) ExitProcess(18);
    if (IFileDialog_Show(common,NULL)!=HRESULT_FROM_WIN32(ERROR_INVALID_NAME)) ExitProcess(19);
    IFileDialog_Release(common);
    IFileOpenDialog_Release(open);

    IClassFactory *factory_save=factory(&f_clssave,20);
    IFileSaveDialog *save=NULL;
    if (IClassFactory_CreateInstance(factory_save,NULL,&f_save,(void **)&save)!=S_OK || !save)
        ExitProcess(21);
    IClassFactory_Release(factory_save);
    if (IFileSaveDialog_SetDefaultExtension(save,L"txt")!=S_OK ||
        IFileSaveDialog_SetFileName(save,L"New.txt")!=S_OK ||
        IFileSaveDialog_SetTitle(save,L"Save guest document")!=S_OK) ExitProcess(22);
    if (IFileSaveDialog_Show(save,NULL)!=E_ACCESSDENIED) ExitProcess(23);
    if (IFileSaveDialog_Show(save,NULL)!=HRESULT_FROM_WIN32(ERROR_FILE_EXISTS)) ExitProcess(24);
    if (IFileSaveDialog_Show(save,NULL)!=S_OK || IFileSaveDialog_GetResult(save,&item)!=S_OK)
        ExitProcess(25);
    check_item(item,existing_save,25);
    IShellItem_Release(item);
    if (IFileSaveDialog_Show(save,NULL)!=S_OK || IFileSaveDialog_GetResult(save,&item)!=S_OK)
        ExitProcess(26);
    check_item(item,selected_save,26);
    IShellItem_Release(item);
    IFileSaveDialog_Release(save);
    ExitProcess(42);
}
