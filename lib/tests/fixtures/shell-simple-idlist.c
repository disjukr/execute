#include <windows.h>
#include <shlobj.h>

/* The import library maps this private test symbol to #162 NONAME. */
__declspec(dllimport) PIDLIST_ABSOLUTE WINAPI OrdinalSimpleIDList(LPCWSTR name);
typedef unsigned (WINAPI *releases_fn)(void);
static releases_fn releases;
static unsigned released;

static BOOL same_path(LPCWSTR a,LPCWSTR b)
{
    do { if (*a!=*b++) return FALSE; } while (*a++);
    return TRUE;
}

static void check_path(LPCWSTR input,LPCWSTR expected,BYTE expected_type,UINT code)
{
    PIDLIST_ABSOLUTE id=OrdinalSimpleIDList(input);
    WCHAR decoded[MAX_PATH];
    if (!id || !SHGetPathFromIDListW(id,decoded) || !same_path(decoded,expected)) ExitProcess(code);
    const BYTE *leaf=(const BYTE *)ILFindLastID(id);
    if (!leaf || leaf[2]!=expected_type) ExitProcess(code+1);
    ILFree(id);
    if (releases && releases()!=++released) ExitProcess(code+2);
}

void start(void)
{
    LPCWSTR command=GetCommandLineW();
    while (*command) ++command;
    BOOL provider=command[-1]==L'1';
    if (provider) {
        HMODULE com=LoadLibraryW(L"combase.dll");
        releases=(releases_fn)GetProcAddress(com,"fixtureReleases");
        if (!releases) ExitProcess(1);
    }
    HMODULE shell=GetModuleHandleW(L"shell32.dll");
    if (!shell || GetProcAddress(shell,"SHSimpleIDListFromPath")!=(FARPROC)OrdinalSimpleIDList ||
        GetProcAddress(shell,MAKEINTRESOURCEA(162))!=(FARPROC)OrdinalSimpleIDList ||
        GetProcAddress(shell,MAKEINTRESOURCEA(161)) || GetProcAddress(shell,MAKEINTRESOURCEA(163)))
        ExitProcess(2);
    check_path(L"d:\\",L"D:\\",0x23,3);
    check_path(L"D:\\Missing\\日本.txt",L"D:\\Missing\\日本.txt",0x32,6);
    check_path(L"D:\\Missing\\Folder\\",L"D:\\Missing\\Folder",0x31,9);
    check_path(L"C:\\Known",L"C:\\Known",provider ? 0x31 : 0x32,12);
    if (OrdinalSimpleIDList(NULL) || OrdinalSimpleIDList(L"") ||
        OrdinalSimpleIDList(L"relative.txt") || OrdinalSimpleIDList(L"D:\\a\\..\\b") ||
        OrdinalSimpleIDList(L"D:\\Temp\\NUL.txt") || OrdinalSimpleIDList(L"D:\\file.txt:stream") ||
        OrdinalSimpleIDList(L"\\\\host\\share\\file.txt"))
        ExitProcess(15);
    ExitProcess(42);
}
