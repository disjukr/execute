#define COBJMACROS
#include <windows.h>
#include <shlobj.h>

__declspec(dllimport) PIDLIST_ABSOLUTE WINAPI SHSimpleIDListFromPath(LPCWSTR);

static const GUID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID folder_id={0x000214e6,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID folder2_id={0x93f2f68c,0x1d1b,0x11d3,{0xa3,0x0e,0x00,0xc0,0x4f,0x79,0xab,0xd1}};
static const WCHAR file_path[]=L"C:\\Root\\Projects\\日本語.txt";
static const WCHAR gone_path[]=L"C:\\Root\\Projects\\Gone.txt";
static BOOL same(const WCHAR *a,const WCHAR *b)
{
    do { if (*a!=*b++) return FALSE; } while (*a++);
    return TRUE;
}
static void name(IShellFolder *folder,PCUITEMID_CHILD child,SHGDNF flags,LPCWSTR expected,UINT code)
{
    STRRET value;
    if (IShellFolder_GetDisplayNameOf(folder,child,flags,&value)!=S_OK ||
        value.uType!=STRRET_WSTR || !value.pOleStr || !same(value.pOleStr,expected) ||
        !HeapFree(GetProcessHeap(),0,value.pOleStr)) ExitProcess(code);
}

void start(void)
{
    IShellFolder *folder=(void *)1;
    PCUITEMID_CHILD child=(void *)1;
    if (SHBindToParent(NULL,&folder_id,(void **)&folder,&child)!=E_INVALIDARG || folder || child)
        ExitProcess(1);
    PIDLIST_ABSOLUTE file=SHSimpleIDListFromPath(file_path), gone=SHSimpleIDListFromPath(gone_path);
    if (!file || !gone) ExitProcess(2);
    BYTE desktop[]={0,0};
    if (SHBindToParent((PCIDLIST_ABSOLUTE)desktop,&folder_id,(void **)&folder,&child)
        !=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) || folder || child ||
        SHBindToParent(file,&folder2_id,(void **)&folder,&child)!=E_NOINTERFACE || folder || child)
        ExitProcess(3);
    if (SHBindToParent(file,&folder_id,(void **)&folder,&child)!=S_OK || !folder ||
        child!=(PCUITEMID_CHILD)ILFindLastID((PCUIDLIST_RELATIVE)file)) ExitProcess(4);
    IUnknown *identity=NULL;
    if (IShellFolder_QueryInterface(folder,&unknown_id,(void **)&identity)!=S_OK ||
        identity!=(IUnknown *)folder || IUnknown_Release(identity)!=1)
        ExitProcess(5);
    name(folder,child,SHGDN_NORMAL,L"日本語.txt",6);
    name(folder,child,SHGDN_FORPARSING,file_path,7);
    name(folder,child,SHGDN_FORPARSING|SHGDN_INFOLDER,L"日本語.txt",8);

    IShellFolder *stale_parent=NULL;
    PCUITEMID_CHILD stale=NULL;
    if (SHBindToParent(gone,&folder_id,(void **)&stale_parent,&stale)!=S_OK || !stale_parent ||
        stale!=(PCUITEMID_CHILD)ILFindLastID((PCUIDLIST_RELATIVE)gone)) ExitProcess(9);
    name(stale_parent,stale,SHGDN_FORPARSING,gone_path,10);
    SFGAOF flags=SFGAO_FILESYSTEM|SFGAO_FOLDER|SFGAO_VALIDATE;
    if (IShellFolder_GetAttributesOf(folder,1,&child,&flags)!=S_OK || flags!=SFGAO_FILESYSTEM)
        ExitProcess(11);
    flags=SFGAO_FILESYSTEM;
    if (IShellFolder_GetAttributesOf(stale_parent,1,&stale,&flags)!=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || flags)
        ExitProcess(12);
    flags=SFGAO_FILESYSTEM|SFGAO_FOLDER;
    if (IShellFolder_GetAttributesOf(folder,0,NULL,&flags)!=S_OK || flags!=(SFGAO_FILESYSTEM|SFGAO_FOLDER))
        ExitProcess(13);
    if (IShellFolder_CompareIDs(folder,0,(PCUIDLIST_RELATIVE)child,(PCUIDLIST_RELATIVE)child)!=S_OK ||
        (short)HRESULT_CODE(IShellFolder_CompareIDs(folder,SHCIDS_CANONICALONLY,
                (PCUIDLIST_RELATIVE)stale,(PCUIDLIST_RELATIVE)child))>=0)
        ExitProcess(14);
    if (IShellFolder_Release(stale_parent)!=0) ExitProcess(15);
    ILFree((PIDLIST_RELATIVE)file);
    ILFree((PIDLIST_RELATIVE)gone);

    /* Parent retains its own path after the caller frees both absolute PIDLs. */
    WCHAR next[]=L"Next", grand[]=L"Grand.txt", escape[]=L"..\\Escape";
    ULONG eaten=0;
    flags=SFGAO_FILESYSTEM|SFGAO_FOLDER;
    PIDLIST_RELATIVE relative=NULL, grand_id=NULL;
    if (IShellFolder_ParseDisplayName(folder,NULL,NULL,escape,&eaten,&relative,&flags)!=E_INVALIDARG ||
        relative || eaten || flags) ExitProcess(16);
    flags=SFGAO_FILESYSTEM|SFGAO_FOLDER;
    if (IShellFolder_ParseDisplayName(folder,NULL,NULL,next,&eaten,&relative,&flags)!=S_OK ||
        !relative || eaten!=4 || flags!=(SFGAO_FILESYSTEM|SFGAO_FOLDER)) ExitProcess(17);
    IShellFolder *nested=NULL;
    if (IShellFolder_BindToObject(folder,(PCUIDLIST_RELATIVE)relative,NULL,&folder_id,(void **)&nested)
        !=S_OK || !nested) ExitProcess(18);
    if (IShellFolder_ParseDisplayName(nested,NULL,NULL,grand,NULL,&grand_id,NULL)!=S_OK || !grand_id)
        ExitProcess(19);
    name(nested,(PCUITEMID_CHILD)grand_id,SHGDN_FORPARSING,L"C:\\Root\\Projects\\Next\\Grand.txt",20);
    ILFree(relative);
    ILFree(grand_id);
    WCHAR nested_name[]=L"Next\\Grand.txt";
    if (IShellFolder_ParseDisplayName(folder,NULL,NULL,nested_name,NULL,&grand_id,NULL)!=S_OK || !grand_id)
        ExitProcess(22);
    name(folder,(PCUITEMID_CHILD)grand_id,SHGDN_FORPARSING|SHGDN_INFOLDER,nested_name,23);
    ILFree(grand_id);
    IEnumIDList *empty=NULL;
    PITEMID_CHILD empty_child=(void *)1;
    if (IShellFolder_EnumObjects(nested,NULL,0,&empty)!=S_OK || !empty ||
        IEnumIDList_Next(empty,1,&empty_child,NULL)!=S_FALSE || empty_child || IEnumIDList_Release(empty) ||
        IShellFolder_Release(nested)!=0 || IShellFolder_Release(folder)!=0) ExitProcess(21);
    ExitProcess(42);
}
