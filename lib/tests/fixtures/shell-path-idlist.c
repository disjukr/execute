#include <windows.h>
#include <shlobj.h>

static const BYTE drive[]={25,0,0x23,'d',':','\\',0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
static const BYTE virtual_computer[]={20,0,0x1f,0,0xe0,0x4f,0xd0,0x20,0xea,0x3a,0x69,0x10,
    0xa2,0xd8,0x08,0x00,0x2b,0x30,0x30,0x9d,0,0};
static const WORD desktop=0;
static const WCHAR unicode_file[]=L"C:\\Tools\\日本.ExE";
static const WCHAR configured_desktop[]=L"D:\\Workspaces\\日本";

static BOOL wide_equal(LPCWSTR a,LPCWSTR b)
{
    do { if (*a!=*b++) return FALSE; } while (*a++);
    return TRUE;
}

static BOOL ascii_equal(LPCSTR a,LPCSTR b)
{
    do { if (*a!=*b++) return FALSE; } while (*a++);
    return TRUE;
}

__declspec(dllimport) HRESULT WINAPI OrdinalPathAlloc(PCIDLIST_ABSOLUTE, PWSTR *, GPFIDL_FLAGS);
typedef void (WINAPI *task_free_fn)(void *);
typedef ULONG (WINAPI *task_count_fn)(void);
static task_free_fn task_free;
static task_count_fn task_count;

static void free_owned(void *p)
{
    if (task_free) task_free(p);
    else if (!HeapFree(GetProcessHeap(),0,p)) ExitProcess(20);
}

static void check_path_alloc(PCIDLIST_ABSOLUTE pidl, LPCWSTR expected, UINT failure)
{
    ULONG before=task_count ? task_count() : 0;
    PWSTR first=(PWSTR)1, second=(PWSTR)1;
    if (OrdinalPathAlloc(pidl,&first,GPFIDL_DEFAULT)!=S_OK || !first ||
        OrdinalPathAlloc(pidl,&second,GPFIDL_DEFAULT)!=S_OK || !second || first==second ||
        !wide_equal(first,expected) || !wide_equal(second,expected)) ExitProcess(failure);
    if (task_count && task_count()!=before+2) ExitProcess(21);
    free_owned(first);
    free_owned(second);
    if (task_count && task_count()!=before) ExitProcess(22);
}

void start(void)
{
    LPCWSTR command=GetCommandLineW();
    while (*command) ++command;
    if (command[-1]==L'1') {
        HMODULE lib=LoadLibraryW(L"combase.dll");
        task_free=(task_free_fn)GetProcAddress(lib,"CoTaskMemFree");
        task_count=(task_count_fn)GetProcAddress(lib,"TestComLive");
        if (!task_free || !task_count || task_count()) ExitProcess(23);
    }
    WCHAR path[MAX_PATH];
    path[0]=L'X'; path[1]=L'Y';
    if (SHGetPathFromIDListW(NULL,path) || path[0] || path[1]!=L'Y') ExitProcess(1);
    path[0]=L'X';
    if (SHGetPathFromIDListW((PCIDLIST_ABSOLUTE)virtual_computer,path) || path[0]) ExitProcess(2);
    if (!SHGetPathFromIDListW((PCIDLIST_ABSOLUTE)drive,path) || !wide_equal(path,L"D:\\"))
        ExitProcess(3);
    path[0]=L'X'; path[1]=L'Y';
    if (SHGetPathFromIDListEx((PCIDLIST_ABSOLUTE)drive,path,0,GPFIDL_DEFAULT) ||
        path[0]!=L'X' || path[1]!=L'Y') ExitProcess(4);
    if (SHGetPathFromIDListEx((PCIDLIST_ABSOLUTE)drive,path,3,GPFIDL_DEFAULT) ||
        path[0] || path[1]!=L'Y') ExitProcess(5);
    if (!SHGetPathFromIDListEx((PCIDLIST_ABSOLUTE)drive,path,4,SFGAO_FILESYSTEM) ||
        !wide_equal(path,L"D:\\")) ExitProcess(6);
    if (SHGetPathFromIDListW((PCIDLIST_ABSOLUTE)drive,NULL) ||
        SHGetPathFromIDListEx((PCIDLIST_ABSOLUTE)drive,path,MAX_PATH,GPFIDL_UNCPRINTER) || path[0])
        ExitProcess(7);

    /* A filesystem PIDL preserves its name even after the file is removed.
     * A PCUITEMID_CHILD cannot be treated as an absolute ID list. */
    BYTE deleted[25+14+12+2];
    for (UINT i=0;i<sizeof(deleted);++i) deleted[i]=0;
    for (UINT i=0;i<25;++i) deleted[i]=drive[i];
    BYTE *child=deleted+25;
    child[0]=14+12;
    child[2]=0x32;
    const char name[]="removed.txT";
    for (UINT i=0;i<sizeof(name);++i) child[14+i]=name[i];
    char ascii[MAX_PATH];
    if (!SHGetPathFromIDListA((PCIDLIST_ABSOLUTE)deleted,ascii) ||
        !ascii_equal(ascii,"D:\\removed.txT")) ExitProcess(8);
    ascii[0]='X';
    if (SHGetPathFromIDListA((PCIDLIST_ABSOLUTE)child,ascii) || ascii[0]) ExitProcess(9);
    check_path_alloc((PCIDLIST_ABSOLUTE)deleted,L"D:\\removed.txT",24);
    PWSTR allocated=(PWSTR)1;
    if (OrdinalPathAlloc((PCIDLIST_ABSOLUTE)virtual_computer,&allocated,GPFIDL_DEFAULT)!=E_INVALIDARG || allocated)
        ExitProcess(25);
    allocated=(PWSTR)1;
    if (OrdinalPathAlloc((PCIDLIST_ABSOLUTE)child,&allocated,GPFIDL_DEFAULT)!=E_INVALIDARG || allocated)
        ExitProcess(26);
    allocated=(PWSTR)1;
    if (OrdinalPathAlloc((PCIDLIST_ABSOLUTE)drive,NULL,GPFIDL_DEFAULT)!=E_POINTER ||
        OrdinalPathAlloc((PCIDLIST_ABSOLUTE)drive,&allocated,GPFIDL_ALTNAME)!=E_NOTIMPL || allocated)
        ExitProcess(27);
    check_path_alloc((PCIDLIST_ABSOLUTE)drive,L"D:\\",28);
    child[0]=2;
    if (SHGetPathFromIDListW((PCIDLIST_ABSOLUTE)deleted,path) || path[0]) ExitProcess(10);

    if (command[-1]==L'0') {
        if (SHGetPathFromIDListW((PCIDLIST_ABSOLUTE)&desktop,path) || path[0]) ExitProcess(11);
        allocated=(PWSTR)1;
        if (SUCCEEDED(OrdinalPathAlloc(NULL,&allocated,GPFIDL_DEFAULT)) || allocated) ExitProcess(29);
    } else {
        PIDLIST_ABSOLUTE pidl=NULL;
        if (SHParseDisplayName(unicode_file,NULL,&pidl,0,NULL)!=S_OK || !pidl) ExitProcess(12);
        if (!SHGetPathFromIDListW(pidl,path) || !wide_equal(path,unicode_file)) ExitProcess(13);
        check_path_alloc(pidl,unicode_file,30);
        free_owned(pidl);
        if (task_count()) ExitProcess(31);
        if (!SHGetPathFromIDListW((PCIDLIST_ABSOLUTE)&desktop,path) || !wide_equal(path,configured_desktop))
            ExitProcess(14);
        check_path_alloc((PCIDLIST_ABSOLUTE)&desktop,configured_desktop,32);
        check_path_alloc(NULL,configured_desktop,33);
    }
    ExitProcess(42);
}
