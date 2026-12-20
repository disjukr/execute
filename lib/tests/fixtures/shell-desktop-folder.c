#define COBJMACROS
#include <windows.h>
#include <shlobj.h>

static const IID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID folder_id={0x000214e6,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID folder2_id={0x93f2f68c,0x1d1b,0x11d3,{0xa3,0x0e,0,0xc0,0x4f,0x79,0xab,0xd1}};
static const IID persist_id={0x1ac3d9f0,0x175c,0x11d1,{0x95,0xbe,0,0x60,0x97,0x97,0xea,0x4f}};
static const IID arbitrary={0xaabbccdd,0xabcd,0xef09,{1,2,3,4,5,6,7,8}};
static const CLSID desktop_class={0x00021400,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID storage_fmtid={0xb725f130,0x47ef,0x101a,{0xa5,0xf1,2,0x60,0x8c,0x9e,0xeb,0xac}};
static const BYTE computer[]={20,0,0x1f,0,0xe0,0x4f,0xd0,0x20,0xea,0x3a,0x69,0x10,
    0xa2,0xd8,8,0,0x2b,0x30,0x30,0x9d,0,0};
static const WCHAR directory[]=L"C:\\Guest\\Projects";
static const WCHAR filename[]=L"C:\\Guest\\Test.txt";
static const WCHAR missing[]=L"C:\\Guest\\Missing";
static const WCHAR desktop_path[]=L"E:\\Workspace\\Desktop";
static const WCHAR album_path[]=L"E:\\Workspace\\Desktop\\資料";
typedef ULONG (WINAPI *live_fn)(void);
typedef void (WINAPI *free_fn)(void *);
static live_fn live;
static free_fn free_task;

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    for (;;++a,++b) { if (*a!=*b) return FALSE; if (!*a) return TRUE; }
}
static BOOL equal(const void *first,const void *second,UINT n)
{
    const BYTE *a=first,*b=second;
    for (UINT i=0;i<n;++i) if (a[i]!=b[i]) return FALSE;
    return TRUE;
}
static void give_back(LPWSTR text)
{
    if (free_task) free_task(text);
    else if (!HeapFree(GetProcessHeap(),0,text)) ExitProcess(100);
}
static void expect_name(IShellFolder *folder,PCUITEMID_CHILD pidl,SHGDNF flags,LPCWSTR expected,UINT err)
{
    STRRET str;
    if (IShellFolder_GetDisplayNameOf(folder,pidl,flags,&str)!=S_OK || str.uType!=STRRET_WSTR ||
        !str.pOleStr || !same(str.pOleStr,expected)) ExitProcess(err);
    give_back(str.pOleStr);
}
static PIDLIST_RELATIVE parse(IShellFolder *folder,LPWSTR name,ULONG want,ULONG expected,UINT err)
{
    ULONG seen=(ULONG)-1,len=0;
    while (name[len]) ++len;
    PIDLIST_RELATIVE pidl=NULL;
    if (IShellFolder_ParseDisplayName(folder,NULL,NULL,name,&seen,&pidl,&want)!=S_OK ||
        !pidl || seen!=len || want!=expected) ExitProcess(err);
    return pidl;
}

static void create_folders(void)
{
    HMODULE shell=GetModuleHandleW(L"shell32.dll");
    PIDLIST_ABSOLUTE (WINAPI *parse_wide)(LPCWSTR)=(void *)GetProcAddress(shell,(LPCSTR)190);
    PIDLIST_ABSOLUTE (WINAPI *parse_nt)(LPCWSTR)=(void *)GetProcAddress(shell,(LPCSTR)157);
    if (!shell || !parse_wide || !parse_nt ||
        (FARPROC)parse_wide!=GetProcAddress(shell,"ILCreateFromPathW") ||
        (FARPROC)parse_nt!=GetProcAddress(shell,"ILCreateFromPath") ||
        GetProcAddress(shell,(LPCSTR)165)!=GetProcAddress(shell,"SHCreateDirectory") ||
        GetProcAddress(shell,(LPCSTR)340)!=GetProcAddress(shell,"SHCreateDirectoryExW")) ExitProcess(41);
    static const WCHAR nested[]=L"D:\\資料\\저장\\하위";
    static const WCHAR file[]=L"D:\\資料\\메모.txt";
    if (SHCreateDirectoryExW(NULL,L"relative\\test",NULL)!=ERROR_BAD_PATHNAME ||
        GetLastError()!=ERROR_BAD_PATHNAME || parse_wide(nested)) ExitProcess(43);
    if (SHCreateDirectoryExW(NULL,nested,NULL)!=ERROR_SUCCESS || GetLastError() ||
        SHCreateDirectory(NULL,nested)!=ERROR_ALREADY_EXISTS ||
        GetLastError()!=ERROR_ALREADY_EXISTS) ExitProcess(44);
    if (SHCreateDirectory(NULL,file)!=ERROR_ALREADY_EXISTS ||
        SHCreateDirectory(NULL,L"D:\\資料\\메모.txt\\child")!=ERROR_PATH_NOT_FOUND) ExitProcess(45);
    if (SHCreateDirectory(NULL,L"D:\\資料\\New\\Nested\\")!=ERROR_SUCCESS ||
        SHCreateDirectory(NULL,L"D:\\資料\\New\\Nested")!=ERROR_ALREADY_EXISTS) ExitProcess(46);
    PIDLIST_ABSOLUTE a=parse_wide(nested),b=parse_nt(file),desktop=parse_wide(L"");
    WCHAR path[MAX_PATH];
    if (!a || !b || !desktop || ILGetSize(desktop)!=sizeof(WORD) ||
        !SHGetPathFromIDListW(a,path) || !same(path,nested) ||
        !SHGetPathFromIDListW(b,path) || !same(path,file)) ExitProcess(47);
    ILFree(a);
    ILFree(b);
    ILFree(desktop);
}

static void expect_description(IShellFolder *folder,PCUITEMID_CHILD child,DWORD type,UINT err)
{
    SHDESCRIPTIONID desc;
    if (SHGetDataFromIDListW(folder,child,SHGDFIL_DESCRIPTIONID,&desc,sizeof(desc))!=S_OK ||
        desc.dwDescriptionId!=type) ExitProcess(err);
    DWORD partial=0xffffffff;
    if (SHGetDataFromIDListW(folder,child,SHGDFIL_DESCRIPTIONID,&partial,1)!=S_OK ||
        partial!=(0xffffff00|type)) ExitProcess(err);
}

static void check_find_data(IShellFolder *folder,PCUITEMID_CHILD child)
{
    WIN32_FIND_DATAW data;
    HMODULE shell=GetModuleHandleW(L"shell32.dll");
    if (!GetProcAddress(shell,"SHGetDataFromIDListW") ||
        GetProcAddress(shell,(LPCSTR)492)!=GetProcAddress(shell,"SHGetDataFromIDListW")) ExitProcess(48);
    expect_description(folder,child,SHDID_FS_FILE,49);
    static const BYTE legacy[]={40,0,0x32,0,5,0,0,0,0,0,0,0,0x20,0,
        'L','o','n','g','F','i','l','e','.','t','x','t',0,
        'L','O','N','G','F','I','~','1','.','T','X','T',0,0,0};
    if (SHGetDataFromIDListW(folder,(PCUITEMID_CHILD)legacy,SHGDFIL_FINDDATA,&data,sizeof(data))!=S_OK ||
        !same(data.cFileName,L"LongFile.txt") || !same(data.cAlternateFileName,L"LONGFI~1.TXT") ||
        data.dwFileAttributes!=FILE_ATTRIBUTE_ARCHIVE || data.nFileSizeLow!=5) ExitProcess(62);
    data.dwFileAttributes=0xabababab;
    if (SHGetDataFromIDListW(folder,child,SHGDFIL_FINDDATA,&data,1)!=DISP_E_BUFFERTOOSMALL ||
        data.dwFileAttributes!=0xababab00 ||
        SHGetDataFromIDListW(folder,child,42,&data,sizeof(data))!=E_INVALIDARG ||
        data.dwFileAttributes || SHGetDataFromIDListW(folder,child,SHGDFIL_NETRESOURCE,&data,sizeof(data))!=E_FAIL)
        ExitProcess(50);
    PIDLIST_RELATIVE parsed=parse(folder,L"메모.txt",SFGAO_FILESYSTEM,SFGAO_FILESYSTEM,51);
    HANDLE file=CreateFileW(L"D:\\資料\\메모.txt",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    if (file==INVALID_HANDLE_VALUE || !CloseHandle(file)) ExitProcess(52);
    /* Enumerated and parsed PIDLs both describe the pre-truncation file. */
    for (int i=0;i<2;++i) {
        if (SHGetDataFromIDListW(folder,i ? parsed : child,SHGDFIL_FINDDATA,&data,sizeof(data))!=S_OK ||
            !same(data.cFileName,L"메모.txt") || data.cAlternateFileName[0] ||
            !data.dwFileAttributes || (data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) ||
            data.nFileSizeLow!=1 || data.nFileSizeHigh) ExitProcess(53+i);
        if (data.ftCreationTime.dwLowDateTime!=0xabdd4e00 || data.ftCreationTime.dwHighDateTime!=0x01dbf032 ||
            data.ftLastAccessTime.dwLowDateTime!=0x231ade00 || data.ftLastAccessTime.dwHighDateTime!=0x01dbf043 ||
            data.ftLastWriteTime.dwLowDateTime!=0xbeef7654 || data.ftLastWriteTime.dwHighDateTime!=0x01dbf065)
            ExitProcess(55+i);
    }
    ILFree(parsed);
}

/* Traverse the same relative PIDLs used by a shell tree. The browser
 * fixture provides two RAM drives with a single child on D:. */
static void browse_drives(IShellFolder *pc)
{
    IEnumIDList *drives=NULL,*other=NULL;
    PITEMID_CHILD ids[3]={NULL,NULL,NULL},copy=NULL;
    ULONG count=77;
    if (IShellFolder_EnumObjects(pc,NULL,SHCONTF_FOLDERS,&drives)!=S_OK ||
        IEnumIDList_Next(drives,2,ids,NULL)!=E_INVALIDARG ||
        IEnumIDList_Skip(drives,1)!=S_OK || IEnumIDList_Clone(drives,&other)!=S_OK ||
        IEnumIDList_Reset(drives)!=S_OK || IEnumIDList_Next(drives,3,ids,&count)!=S_FALSE ||
        count!=2 || !ids[0] || !ids[1] || ids[2] || IEnumIDList_Release(drives)) ExitProcess(30);
    if (IEnumIDList_Next(other,1,&copy,NULL)!=S_OK || !copy || copy==ids[1] ||
        !ILIsEqual(copy,ids[1]) || IEnumIDList_Skip(other,1)!=S_FALSE || IEnumIDList_Release(other))
        ExitProcess(31);
    expect_name(pc,ids[0],SHGDN_FORPARSING,L"C:\\",32);
    expect_name(pc,ids[1],SHGDN_FORPARSING,L"D:\\",33);
    expect_description(pc,ids[1],SHDID_COMPUTER_RAMDISK,57);
    WIN32_FIND_DATAW data;
    if (SHGetDataFromIDListW(pc,ids[1],SHGDFIL_FINDDATA,&data,sizeof(data))!=E_FAIL) ExitProcess(58);
    IShellFolder *drive=NULL,*folder=NULL;
    if (IShellFolder_BindToObject(pc,copy,NULL,&folder_id,(void **)&drive)!=S_OK || !drive)
        ExitProcess(34);
    ILFree(ids[0]); ILFree(ids[1]); ILFree(copy);
    IEnumIDList *list=NULL;
    if (IShellFolder_EnumObjects(drive,NULL,SHCONTF_FOLDERS|SHCONTF_ENABLE_ASYNC,&list)!=S_OK ||
        IEnumIDList_Next(list,2,ids,&count)!=S_FALSE || count!=1 || IEnumIDList_Release(list))
        ExitProcess(35);
    expect_name(drive,ids[0],SHGDN_NORMAL,L"資料",36);
    expect_description(drive,ids[0],SHDID_FS_DIRECTORY,59);
    if (SHGetDataFromIDListW(drive,ids[0],SHGDFIL_FINDDATA,&data,sizeof(data))!=S_OK ||
        !(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) || !same(data.cFileName,L"資料")) ExitProcess(60);
    if (IShellFolder_BindToObject(drive,ids[0],NULL,&folder_id,(void **)&folder)!=S_OK ||
        IShellFolder_Release(drive)) ExitProcess(37);
    ILFree(ids[0]);
    if (IShellFolder_EnumObjects(folder,NULL,SHCONTF_NONFOLDERS,&list)!=S_OK ||
        IEnumIDList_Next(list,2,ids,&count)!=S_FALSE || count!=1 || IEnumIDList_Release(list))
        ExitProcess(38);
    expect_name(folder,ids[0],SHGDN_FORPARSING,L"D:\\資料\\메모.txt",39);
    check_find_data(folder,ids[0]);
    ILFree(ids[0]);
    if (IShellFolder_Release(folder)) ExitProcess(40);
    create_folders();
}

void start(void)
{
    const WCHAR *mode=GetCommandLineW();
    while (*mode) ++mode;
    BOOL scoped=mode[-1]==L'1';
    if (scoped) {
        HMODULE lib=LoadLibraryW(L"combase.dll");
        live=(live_fn)GetProcAddress(lib,"TestComLive");
        free_task=(free_fn)GetProcAddress(lib,"CoTaskMemFree");
        if (!live || !free_task || live()) ExitProcess(1);
    }

    IShellFolder *root=(void *)1,*second=NULL;
    IShellFolder2 *details=NULL;
    IPersistFolder2 *persist=NULL;
    IUnknown *identity=NULL;
    void *none=(void *)1;
    if (SHGetDesktopFolder(NULL)!=E_INVALIDARG ||
        SHGetDesktopFolder(&root)!=S_OK || !root || SHGetDesktopFolder(&second)!=S_OK ||
        root!=second || IShellFolder_Release(second)!=2) ExitProcess(2);
    expect_description(root,(PCUITEMID_CHILD)computer,SHDID_ROOT_REGITEM,61);
    if (IShellFolder_QueryInterface(root,&folder2_id,(void **)&details)!=S_OK ||
        (void *)details!=(void *)root ||
        IShellFolder_QueryInterface(root,&persist_id,(void **)&persist)!=S_OK ||
        !persist || (void *)persist==(void *)root ||
        IPersistFolder2_QueryInterface(persist,&unknown_id,(void **)&identity)!=S_OK ||
        (void *)identity!=(void *)root || IUnknown_Release(identity)!=4 ||
        IShellFolder2_QueryInterface(details,&arbitrary,&none)!=E_NOINTERFACE || none)
        ExitProcess(3);

    CLSID clsid;
    PIDLIST_ABSOLUTE a=NULL,b=NULL;
    if (IPersistFolder2_GetClassID(persist,&clsid)!=S_OK || !equal(&clsid,&desktop_class,sizeof(CLSID)) ||
        IPersistFolder2_GetCurFolder(persist,&a)!=S_OK || IPersistFolder2_GetCurFolder(persist,&b)!=S_OK ||
        !a || !b || a==b || a->mkid.cb || b->mkid.cb || !ILIsEqual(a,b) ||
        IPersistFolder2_Initialize(persist,a)!=E_NOTIMPL ||
        (live && live()!=2) || IPersistFolder2_Release(persist)!=3) ExitProcess(4);
    ILFree((PIDLIST_RELATIVE)b);
    SFGAOF attrs=SFGAO_VALIDATE|SFGAO_FOLDER|SFGAO_FILESYSTEM;
    if (IShellFolder_GetAttributesOf(root,0,NULL,&attrs)!=S_OK || attrs!=SFGAO_FOLDER)
        ExitProcess(5);

    SHCOLSTATEF col;
    SHCOLUMNID scid;
    SHELLDETAILS cell;
    if (IShellFolder2_GetDefaultColumnState(details,0,&col)!=S_OK ||
        col!=(SHCOLSTATE_TYPE_STR|SHCOLSTATE_ONBYDEFAULT) ||
        IShellFolder2_MapColumnToSCID(details,0,&scid)!=S_OK || scid.pid!=10 ||
        !equal(&scid.fmtid,&storage_fmtid,sizeof(GUID)) ||
        IShellFolder2_MapColumnToSCID(details,1,&scid)!=E_NOTIMPL || scid.pid ||
        IShellFolder2_GetDetailsOf(details,NULL,0,&cell)!=E_NOTIMPL || cell.str.pOleStr)
        ExitProcess(6);

    IShellFolder *pc=NULL;
    if (IShellFolder_EnumObjects(root,NULL,SHCONTF_FOLDERS,NULL)!=E_POINTER ||
        IShellFolder_BindToObject(root,(PCUIDLIST_RELATIVE)computer,NULL,&folder_id,(void **)&pc)!=S_OK || !pc ||
        IShellFolder_CreateViewObject(root,NULL,&arbitrary,&none)!=E_NOTIMPL || none)
        ExitProcess(7);
    if (!scoped) {
        IEnumIDList *list=NULL;
        PITEMID_CHILD child=NULL;
        if (IShellFolder_EnumObjects(root,NULL,SHCONTF_FOLDERS,&list)!=S_OK ||
            IEnumIDList_Next(list,1,&child,NULL)!=S_OK || !child ||
            !equal(child,computer,sizeof(computer)) || IEnumIDList_Release(list)) ExitProcess(23);
        ILFree(child);
    }
    if (mode[-1]==L'2') browse_drives(pc);
    if (IShellFolder_Release(pc)) ExitProcess(24);
    WCHAR escape[]=L"..\\Outside";
    PIDLIST_RELATIVE rejected=(void *)1;
    ULONG seen=99; attrs=SFGAO_FOLDER;
    if (IShellFolder_ParseDisplayName(root,NULL,NULL,escape,&seen,&rejected,&attrs)!=E_INVALIDARG ||
        rejected || seen || attrs) ExitProcess(8);
    if (!scoped && mode[-1]!=L'2') {
        STRRET result;
        attrs=SFGAO_FOLDER;
        if (IShellFolder_ParseDisplayName(root,NULL,NULL,(LPWSTR)directory,&seen,&rejected,&attrs)!=E_NOTIMPL ||
            rejected || seen || attrs ||
            SUCCEEDED(IShellFolder_GetDisplayNameOf(root,(PCUITEMID_CHILD)a,SHGDN_FORPARSING,&result)) ||
            result.pOleStr) ExitProcess(9);
    } else if (scoped) {
        PIDLIST_RELATIVE dir=parse(root,(LPWSTR)directory,SFGAO_FOLDER|SFGAO_FILESYSTEM,
                                  SFGAO_FOLDER|SFGAO_FILESYSTEM,10);
        IShellFolder *child=NULL;
        if (dir->mkid.cb!=20 || !equal(dir,computer,20) ||
            IShellFolder_BindToObject(root,dir,NULL,&folder_id,(void **)&child)!=S_OK ||
            !child || root==child || IShellFolder_Release(child)!=0) ExitProcess(11);
        PCUITEMID_CHILD child_id=(PCUITEMID_CHILD)dir;
        attrs=SFGAO_FOLDER|SFGAO_FILESYSTEM|SFGAO_VALIDATE;
        if (IShellFolder_GetAttributesOf(root,1,&child_id,&attrs)!=S_OK ||
            attrs!=(SFGAO_FOLDER|SFGAO_FILESYSTEM)) ExitProcess(12);
        expect_name(root,child_id,SHGDN_FORPARSING,directory,13);
        expect_name(root,child_id,SHGDN_NORMAL,L"Projects",14);
        PIDLIST_RELATIVE file=parse(root,(LPWSTR)filename,SFGAO_FOLDER|SFGAO_FILESYSTEM,SFGAO_FILESYSTEM,15);
        if (IShellFolder_BindToObject(root,file,NULL,&folder_id,&none)!=HRESULT_FROM_WIN32(ERROR_DIRECTORY) || none ||
            IShellFolder_ParseDisplayName(root,NULL,NULL,(LPWSTR)missing,&seen,&rejected,NULL)!=
                HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || rejected || seen ||
            (short)HRESULT_CODE(IShellFolder_CompareIDs(root,SHCIDS_CANONICALONLY,dir,file))>=0)
            ExitProcess(16);
        expect_name(root,(PCUITEMID_CHILD)a,SHGDN_FORPARSING,desktop_path,17);

        WCHAR relative[]=L"資料";
        PIDLIST_RELATIVE album=parse(root,relative,SFGAO_FOLDER,SFGAO_FOLDER,18);
        if (!album->mkid.cb || album->mkid.abID[0]!=0x31 ||
            IShellFolder_BindToObject(root,album,NULL,&folder_id,(void **)&child)!=S_OK ||
            !child || child==root || IShellFolder_Release(child)!=0) ExitProcess(19);
        expect_name(root,(PCUITEMID_CHILD)album,SHGDN_FORPARSING,album_path,20);
        if (IShellFolder2_GetDetailsOf(details,(PCUITEMID_CHILD)album,0,&cell)!=S_OK ||
            cell.fmt!=1 || cell.cxChar!=15 || cell.str.uType!=STRRET_WSTR ||
            !same(cell.str.pOleStr,relative)) ExitProcess(21);
        give_back(cell.str.pOleStr);
        ILFree(dir); ILFree(file); ILFree(album);
    }
    ILFree((PIDLIST_RELATIVE)a);
    if ((live && live()) || IShellFolder2_Release(details)!=2 || IShellFolder_Release(root)!=1 ||
        SHGetDesktopFolder(&second)!=S_OK || second!=root || IShellFolder_Release(second)!=1)
        ExitProcess(22);
    ExitProcess(42);
}
