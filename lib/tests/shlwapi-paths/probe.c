#include <windows.h>

__declspec(dllimport) void WINAPI PathStripPathW(WCHAR *);
__declspec(dllimport) BOOL WINAPI PathAppendW(WCHAR *,const WCHAR *);
__declspec(dllimport) BOOL WINAPI PathIsPrefixW(const WCHAR *,const WCHAR *);
__declspec(dllimport) WCHAR *WINAPI PathCombineW(WCHAR *,const WCHAR *,const WCHAR *);

static BOOL equal(const WCHAR *left,const WCHAR *right)
{
    while (*left && *left==*right) { ++left; ++right; }
    return *left==*right;
}

void start(void)
{
    static WCHAR path[MAX_PATH+1]=L"C:\\words\\custom.dic";
    PathStripPathW(path);
    if (!equal(path,L"custom.dic")) ExitProcess(1);
    if (PathCombineW(path,L"C:\\words",L"sub\\..\\custom.dic")!=path ||
        !equal(path,L"C:\\words\\custom.dic")) ExitProcess(2);
    if (PathCombineW(path,path,L"\\dictionary.dic")!=path || !equal(path,L"C:\\dictionary.dic"))
        ExitProcess(3);
    if (PathCombineW(path,L"C:\\words",L"D:\\other")!=path || !equal(path,L"D:\\other"))
        ExitProcess(4);
    if (!PathAppendW(path,L"\\custom.dic") || !equal(path,L"D:\\other\\custom.dic")) ExitProcess(5);
    if (!PathIsPrefixW(L"d:\\OTHER",path) || PathIsPrefixW(L"D:\\oth",path) ||
        PathIsPrefixW(NULL,path) || !PathIsPrefixW(L"C:\\Ä",L"c:\\ä\\name")) ExitProcess(6);
    if (PathCombineW(path,NULL,NULL) || path[0]) ExitProcess(7);
    for (unsigned i=0;i<MAX_PATH-1;i++) path[i]=L'x';
    path[MAX_PATH-1]=0;
    path[MAX_PATH]=L'!';
    if (PathAppendW(path,L"x") || path[0] || path[MAX_PATH]!=L'!') ExitProcess(8);
    ExitProcess(42);
}
