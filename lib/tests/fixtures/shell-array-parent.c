#define COBJMACROS
#include <windows.h>
#include <shlobj.h>

#ifdef BUILD_PARENT_ARRAY_ALLOCATOR
/* Uses a guest heap but returned COM pointers aren't heap base pointers.
 * Count outstanding allocations to catch incomplete ownership transfers. */
static ULONG live;
#define TAG UINT64_C(0x4c4c4548534d4f43)
#include <stdint.h>
__declspec(dllexport) void *WINAPI CoTaskMemAlloc(SIZE_T bytes)
{
    if (bytes>(SIZE_T)-1-sizeof(ULONGLONG)) return NULL;
    ULONGLONG *p=HeapAlloc(GetProcessHeap(),0,bytes+sizeof(*p));
    if (!p) return NULL;
    *p=TAG;
    ++live;
    return p+1;
}
__declspec(dllexport) void WINAPI CoTaskMemFree(void *value)
{
    if (!value) return;
    ULONGLONG *p=(ULONGLONG *)value-1;
    if (*p!=TAG) ExitProcess(100);
    *p=0;
    if (!HeapFree(GetProcessHeap(),0,p) || !live) ExitProcess(101);
    --live;
}
__declspec(dllexport) ULONG WINAPI TestComLive(void) { return live; }
#else

__declspec(dllimport) PIDLIST_ABSOLUTE WINAPI SHSimpleIDListFromPath(LPCWSTR);
static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID folder_id={0x000214e6,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID persist_id={0x1ac3d9f0,0x175c,0x11d1,{0x95,0xbe,0x00,0x60,0x97,0x97,0xea,0x4f}};
static const WCHAR root[]=L"C:\\Work\\Root\\日本.txt";
static const WCHAR other[]=L"C:\\Work\\Other\\日本.txt";
static const WCHAR missing[]=L"C:\\Work\\Root\\Missing.txt";
static const WCHAR expected_parent[]=L"C:\\Work\\Root";

typedef void (WINAPI *release_fn)(void *);
typedef ULONG (WINAPI *live_fn)(void);
static release_fn free_com;
static live_fn live;

static BOOL same(const WCHAR *a,const WCHAR *b)
{
    do { if (*a!=*b++) return FALSE; } while (*a++);
    return TRUE;
}
static void ensure_live(ULONG count,UINT code)
{
    if (live && live()!=count) ExitProcess(code);
}
static void check_array(IShellItemArray *array,LPCWSTR path,UINT count,UINT code)
{
    DWORD n;
    if (!array || IShellItemArray_GetCount(array,&n)!=S_OK || n!=count) ExitProcess(code);
    for (UINT i=0;i<count;++i) {
        IShellItem *item=NULL;
        LPWSTR value=NULL;
        if (IShellItemArray_GetItemAt(array,i,&item)!=S_OK || !item ||
            IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&value)!=S_OK || !value ||
            !same(value,path)) ExitProcess(code+1);
        if (free_com) free_com(value);
        else if (!HeapFree(GetProcessHeap(),0,value)) ExitProcess(code+2);
        if (IShellItem_Release(item)!=1) ExitProcess(code+3);
    }
    if (IShellItemArray_Release(array)!=0) ExitProcess(code+4);
}

void start(void)
{
    const WCHAR *args=GetCommandLineW();
    while (*args) ++args;
    if (args[-1]==L'1') {
        HMODULE lib=LoadLibraryW(L"combase.dll");
        free_com=(release_fn)GetProcAddress(lib,"CoTaskMemFree");
        live=(live_fn)GetProcAddress(lib,"TestComLive");
        if (!free_com || !live) ExitProcess(1);
    }
    PIDLIST_ABSOLUTE rooted=SHSimpleIDListFromPath(root);
    PIDLIST_ABSOLUTE unrelated=SHSimpleIDListFromPath(other);
    PIDLIST_ABSOLUTE deleted=SHSimpleIDListFromPath(missing);
    if (!rooted || !unrelated || !deleted) ExitProcess(2);
    ensure_live(3,3);

    IShellFolder *folder=NULL,*other_folder=NULL;
    PCUITEMID_CHILD relative=NULL,other_relative=NULL;
    if (SHBindToParent(rooted,&folder_id,(void **)&folder,&relative)!=S_OK || !folder || !relative ||
        SHBindToParent(unrelated,&folder_id,(void **)&other_folder,&other_relative)!=S_OK ||
        !other_folder || !other_relative) ExitProcess(4);

    IPersistFolder2 *persist=NULL;
    IUnknown *identity=NULL;
    PIDLIST_ABSOLUTE parent=NULL, clone=NULL;
    if (IShellFolder_QueryInterface(folder,&persist_id,(void **)&persist)!=S_OK || !persist ||
        IPersistFolder2_QueryInterface(persist,&unknown_id,(void **)&identity)!=S_OK ||
        identity!=(IUnknown *)folder || IUnknown_Release(identity)!=2 ||
        IPersistFolder2_GetCurFolder(persist,&parent)!=S_OK || !parent ||
        IPersistFolder2_GetCurFolder(persist,&clone)!=S_OK || !clone || clone==parent ||
        !ILIsEqual(parent,clone) || IPersistFolder2_Release(persist)!=1) ExitProcess(5);
    WCHAR value[MAX_PATH];
    if (!SHGetPathFromIDListW(parent,value) || !same(value,expected_parent)) ExitProcess(6);
    ILFree((PIDLIST_RELATIVE)clone);
    ensure_live(4,7);

    PCUITEMID_CHILD children[]={relative,relative};
    IShellItemArray *out=(void *)1;
    if (SHCreateShellItemArray(NULL,NULL,2,children,&out)!=E_POINTER || out ||
        SHCreateShellItemArray(parent,NULL,2,NULL,&out)!=E_INVALIDARG || out ||
        SHCreateShellItemArray(parent,NULL,0,children,&out)!=E_FAIL || out) ExitProcess(8);

    /* The explicit PIDL wins over a different, valid IShellFolder. */
    if (SHCreateShellItemArray(parent,other_folder,2,children,&out)!=S_OK) ExitProcess(9);
    check_array(out,root,2,10);
    ensure_live(4,15);

    if (SHCreateShellItemArray(NULL,folder,2,children,&out)!=S_OK) ExitProcess(16);
    check_array(out,root,2,17);
    ensure_live(4,22);

    children[1]=(PCUITEMID_CHILD)ILFindLastID((PCUIDLIST_RELATIVE)deleted);
    if (SHCreateShellItemArray(NULL,folder,2,children,&out)!=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
        out) ExitProcess(23);
    ensure_live(4,24);

    children[1]=(PCUITEMID_CHILD)unrelated;
    if (SHCreateShellItemArray(parent,NULL,2,children,&out)!=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) ||
        out) ExitProcess(25);
    ensure_live(4,26);

    BYTE desktop[]={0,0};
    PCUITEMID_CHILD desktop_child=(PCUITEMID_CHILD)unrelated;
    if (SHCreateShellItemArray((PCIDLIST_ABSOLUTE)desktop,NULL,1,&desktop_child,&out)!=S_OK)
        ExitProcess(27);

    /* The returned array stays alive after every input and parent object dies. */
    ILFree((PIDLIST_RELATIVE)parent);
    ILFree((PIDLIST_RELATIVE)deleted);
    ILFree((PIDLIST_RELATIVE)unrelated);
    ILFree((PIDLIST_RELATIVE)rooted);
    if (IShellFolder_Release(other_folder)!=0 || IShellFolder_Release(folder)!=0) ExitProcess(28);
    ensure_live(0,29);
    check_array(out,other,1,30);
    ensure_live(0,35);
    ExitProcess(42);
}
#endif
