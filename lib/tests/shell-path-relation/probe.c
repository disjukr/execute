#include <windows.h>
#include <shlobj.h>

__declspec(dllimport) DWORD WINAPI ShellPathRelation850(UINT_PTR,PCWSTR);
_Static_assert(sizeof(void *)==8 && sizeof(WCHAR)==2,"AMD64 UTF-16 ABI");

#define REL(code,a,b,expected) do { \
    if (ShellPathRelation850((UINT_PTR)(a),(b))!=(expected)) ExitProcess(code); \
} while (0)

void start(void)
{
    REL(2,L"C:\\Projects",L"c:\\PROJECTS",2);
    REL(3,L"C:\\Projects\\",L"C:\\Projects",2);
    REL(4,L"C:\\Projects",L"C:\\Projects\\Child\\",12);
    REL(5,L"C:\\Projects\\",L"C:\\Projects\\Child\\Nested",8);
    REL(6,L"C:\\Projects",L"C:\\Projects2\\Child",1);
    REL(7,L"C:\\Projects\\Child",L"C:\\Projects",1);
    REL(8,L"C:\\Projects",L"D:\\Projects\\Child",1);
    REL(9,L"C:\\",L"c:\\One\\Two",8);
    REL(10,L"C:\\Projects",L"C:\\Projects/Child",1);
    REL(11,L"C:\\Projects",L"C:\\Projects\\..\\Child",8);
    REL(12,L"C:\\\u00e4lter",L"c:\\\u00c4LTER\\\u8cc7\u6599",12);
    REL(13,L"\\\\server\\share",L"\\\\SERVER\\Share\\parent\\child",8);
    REL(14,L"C:\\Projects",L"C:\\Projects\\\\child",8);
    REL(15,L"C:\\Projects",L"C:\\Projects\\\\",12);
    REL(16,L"",L"",2);
    REL(17,L"X",L"",1);
    REL(18,L"",L"C:\\",1);

    const WCHAR *end=GetCommandLineW();
    while (*end) ++end;
    if (end[-1]==L'1') {
        PCWSTR docs=L"E:\\Scope\\\u8cc7\u6599";
        PCWSTR immediate=L"e:\\scope\\\u8cc7\u6599\\memo.txt";
        REL(19,CSIDL_PERSONAL,docs,2); /* existing */
        REL(20,CSIDL_PERSONAL|CSIDL_FLAG_CREATE,immediate,12); /* existing, no write */
        REL(21,CSIDL_PERSONAL|CSIDL_FLAG_CREATE,docs,1); /* missing, no write */
        REL(22,CSIDL_PERSONAL,docs,1); /* denied */
        REL(23,CSIDL_PERSONAL|CSIDL_FLAG_DONT_VERIFY,immediate,12);
        REL(24,CSIDL_PERSONAL|CSIDL_FLAG_DONT_VERIFY|CSIDL_FLAG_CREATE,docs,2);
        REL(25,CSIDL_PERSONAL|CSIDL_FLAG_DONT_VERIFY,L"E:\\Scope\\\u8cc7\u6599\\..\\memo.txt",8);
    } else {
        WCHAR windows[MAX_PATH];
        if (SHGetFolderPathW(NULL,CSIDL_WINDOWS|CSIDL_FLAG_DONT_VERIFY,NULL,
                             SHGFP_TYPE_CURRENT,windows)!=S_OK) ExitProcess(26);
        REL(27,CSIDL_WINDOWS,windows,1); /* no stat provider */
        REL(28,CSIDL_WINDOWS|CSIDL_FLAG_CREATE,windows,1);
        REL(29,CSIDL_WINDOWS|CSIDL_FLAG_DONT_VERIFY,windows,2);
        REL(30,CSIDL_WINDOWS|CSIDL_FLAG_CREATE|CSIDL_FLAG_DONT_VERIFY,windows,2);
        REL(31,CSIDL_PERSONAL|CSIDL_FLAG_DONT_VERIFY,L"E:\\Scope\\\u8cc7\u6599",1); /* no identity */
        REL(32,CSIDL_DRIVES|CSIDL_FLAG_DONT_VERIFY,windows,1);
        REL(33,0xffff,windows,1);
    }
    ExitProcess(42);
}
