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

void start(void)
{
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
    child[0]=2;
    if (SHGetPathFromIDListW((PCIDLIST_ABSOLUTE)deleted,path) || path[0]) ExitProcess(10);

    LPCWSTR command=GetCommandLineW();
    while (*command) ++command;
    if (command[-1]==L'0') {
        if (SHGetPathFromIDListW((PCIDLIST_ABSOLUTE)&desktop,path) || path[0]) ExitProcess(11);
    } else {
        PIDLIST_ABSOLUTE pidl=NULL;
        if (SHParseDisplayName(unicode_file,NULL,&pidl,0,NULL)!=S_OK || !pidl) ExitProcess(12);
        if (!SHGetPathFromIDListW(pidl,path) || !wide_equal(path,unicode_file) ||
            !HeapFree(GetProcessHeap(),0,pidl)) ExitProcess(13);
        if (!SHGetPathFromIDListW((PCIDLIST_ABSOLUTE)&desktop,path) || !wide_equal(path,configured_desktop))
            ExitProcess(14);
    }
    ExitProcess(42);
}
