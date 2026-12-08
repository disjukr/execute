#include <windows.h>
#include <shlobj.h>

__declspec(dllimport) HRESULT WINAPI OrdinalCreatePath(LPCWSTR,PIDLIST_ABSOLUTE *,DWORD *);
typedef unsigned (WINAPI *release_count)(void);

static const WCHAR filename[]=L"C:\\Tools\\日本.ExE";
static const WCHAR directory[]=L"C:\\Tools";
static const WCHAR missing[]=L"C:\\Tools\\missing.exe";
static const WCHAR denied[]=L"C:\\Denied\\blocked.txt";
static const DWORD request=SFGAO_FILESYSTEM|SFGAO_FOLDER|SFGAO_FILESYSANCESTOR|SFGAO_CANRENAME;

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    for (;;++a,++b) {
        if (*a!=*b) return FALSE;
        if (!*a) return TRUE;
    }
}
static BOOL fails(LPCWSTR path,HRESULT expected)
{
    PIDLIST_ABSOLUTE pidl=(void *)(UINT_PTR)1;
    DWORD attributes=request;
    return OrdinalCreatePath(path,&pidl,&attributes)==expected && !pidl && !attributes;
}
static BOOL desktop_ancestry(PCIDLIST_ABSOLUTE pidl)
{
    static const BYTE computer[]={20,0,0x1f,0,0xe0,0x4f,0xd0,0x20,0xea,0x3a,0x69,0x10,
        0xa2,0xd8,0x08,0x00,0x2b,0x30,0x30,0x9d};
    const BYTE *bytes=(const BYTE *)pidl;
    if (pidl->mkid.cb!=sizeof(computer)) return FALSE;
    for (UINT i=0;i<sizeof(computer);++i)
        if (i!=3 && bytes[i]!=computer[i]) return FALSE; /* sorting byte is not identity */
    return TRUE;
}
static BOOL roundtrip(LPCWSTR path,DWORD input,DWORD expected)
{
    PIDLIST_ABSOLUTE pidl=NULL;
    WCHAR resolved[MAX_PATH];
    if (OrdinalCreatePath(path,&pidl,&input)!=S_OK || input!=expected || !pidl) return FALSE;
    BOOL okay=desktop_ancestry(pidl) && SHGetPathFromIDListW(pidl,resolved) && same(resolved,path);
    ILFree(pidl);
    return okay;
}
void start(void)
{
    HMODULE shell=GetModuleHandleW(L"shell32.dll");
    FARPROC published=GetProcAddress(shell,"SHILCreateFromPath");
    if (!published || published!=(FARPROC)OrdinalCreatePath ||
        published!=GetProcAddress(shell,MAKEINTRESOURCEA(28))) ExitProcess(1);
    DWORD attributes=request;
    if (!fails(NULL,E_INVALIDARG) || !fails(L"",E_INVALIDARG) ||
        OrdinalCreatePath(filename,NULL,&attributes)!=E_INVALIDARG || attributes ||
        !fails(L"C:\\Tools\\..\\escape.txt",HRESULT_FROM_WIN32(ERROR_INVALID_NAME)) ||
        !fails(L"\\\\server\\path\\file",HRESULT_FROM_WIN32(ERROR_INVALID_NAME))) ExitProcess(2);

    LPCWSTR mode=GetCommandLineW();
    while (*mode) ++mode;
    if (mode[-1]==L'0') {
        if (!fails(filename,E_NOTIMPL)) ExitProcess(3);
        ExitProcess(42);
    }
    release_count releases=NULL;
    if (mode[-1]==L'2') {
        HMODULE com=LoadLibraryW(L"combase.dll");
        releases=(release_count)GetProcAddress(com,"fixtureReleases");
        if (!releases || releases()) ExitProcess(4);
    }

    if (!roundtrip(filename,request,SFGAO_FILESYSTEM) ||
        !roundtrip(directory,request,SFGAO_FILESYSTEM|SFGAO_FOLDER|SFGAO_FILESYSANCESTOR) ||
        !roundtrip(directory,SFGAO_CANRENAME,0)) ExitProcess(5);
    PIDLIST_ABSOLUTE pidl=NULL;
    if (OrdinalCreatePath(filename,&pidl,NULL)!=S_OK || !pidl || !desktop_ancestry(pidl)) ExitProcess(6);
    ILFree(pidl);
    if (!fails(missing,HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) || !fails(denied,E_ACCESSDENIED))
        ExitProcess(7);
    if (releases && releases()!=4) ExitProcess(8);
    ExitProcess(42);
}
