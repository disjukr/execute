#include <windows.h>
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#ifdef TEST_WINE_WIN32U
#include "win32u-services.h"
__declspec(dllimport) ATOM WINAPI NtUserRegisterWindowMessage(void *);
__declspec(dllimport) INT WINAPI NtUserGetClipboardFormatName(UINT,WCHAR *,INT);
static UINT reg(LPCWSTR w)
{
    struct { USHORT length, maximum; LPCWSTR ptr; } str={0,0,w};
    if (w) while (w[str.length/2]) str.length+=2;
    str.maximum=str.length;
    return NtUserRegisterWindowMessage(&str);
}
#define REG reg
#define GET NtUserGetClipboardFormatName
#else
#define REG RegisterClipboardFormatW
#define GET GetClipboardFormatNameW
#endif

static const WCHAR name[]=L"Shell IDList Array";
static const WCHAR alias[]=L"sHELL idlIST aRRAY";
static BOOL equal(LPCWSTR a,LPCWSTR b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
static WCHAR hex_digit(unsigned n) {return n<10 ? '0'+n : 'a'+n-10;}
static void check_existing(const WCHAR *command)
{
    unsigned expected=0;
    for (unsigned i=0;i<4;++i) {
        WCHAR ch=command[i];
        if (ch>='0' && ch<='9') ch-='0';
        else if (ch>='a' && ch<='f') ch=10+ch-'a';
        else ExitProcess(21);
        expected=expected*16+ch;
    }
    WCHAR out[32];
    if (GET(expected,out,ARRAY_SIZE(out))!=ARRAY_SIZE(name)-1 ||
        !equal(out,name) || REG(alias)!=expected) ExitProcess(22);
}
void start(void)
{
    WCHAR *command=GetCommandLineW();
    if (*command=='@') {
        check_existing(command+1);
        ExitProcess(42);
    }
#ifdef TEST_WINE_WIN32U
    if (*command=='?') {
        __asm__ volatile("syscall" : : "a" (WINE_REGISTER_WINDOW_MESSAGE_SERVICE) : "rcx","r11","memory");
        ExitProcess(23);
    }
#endif

    SetLastError(123);
    UINT fmt=REG(name);
    if (fmt<0xc000 || fmt>0xffff || REG(alias)!=fmt || GetLastError()!=123) ExitProcess(1);
    WCHAR out[260];
    if (GET(fmt,out,ARRAY_SIZE(out))!=ARRAY_SIZE(name)-1 || !equal(out,name)) ExitProcess(2);
    out[4]=L'!';
    if (GET(fmt,out,4)!=3 || !equal(out,L"She") || out[4]!=L'!') ExitProcess(3);
    out[0]=L'!'; out[1]=L'!';
    if (GET(fmt,out,1) || out[0] || out[1]!=L'!' ||
        GET(fmt,NULL,1) || GetLastError()!=ERROR_NOACCESS ||
        GET(fmt,out,0) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER) ExitProcess(4);
    if (GET(CF_TEXT,out,4) || GET(0xffff,out,4) || out[1]!=L'!') ExitProcess(5);

    UINT unicode=REG(L"\x00c5 special format");
    if (unicode<0xc000 || unicode==fmt || REG(L"\x00e5 SPECIAL FORMAT")!=unicode ||
        GET(unicode,out,ARRAY_SIZE(out))!=16 || !equal(out,L"\x00c5 special format"))
        ExitProcess(6);
    SetLastError(123);
    if (REG(L"#123")!=123 || GetLastError()!=123 || REG(L"#49152") ||
        GetLastError()!=ERROR_INVALID_PARAMETER || REG(NULL) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        REG(L"")) ExitProcess(7);

    WCHAR full[257];
    for (unsigned i=0;i<ARRAY_SIZE(full);++i) full[i]=L'x';
    full[255]=0;
    UINT max=REG(full);
    out[256]=L'!';
    if (max<0xc000 || max==fmt || GET(max,out,256)!=255 || !equal(out,full) || out[256]!=L'!')
        ExitProcess(8);
    full[255]=L'x'; full[256]=0;
    if (REG(full)) ExitProcess(9);

#ifdef TEST_WINE_WIN32U
    struct { USHORT length, maximum; LPCWSTR ptr; } invalid={1,2,L"Q"};
    if (NtUserRegisterWindowMessage(&invalid) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        NtUserRegisterWindowMessage(NULL) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(10);
#else
    char narrow[64];
    if (RegisterClipboardFormatA("shell idLIST array")!=fmt ||
        GetClipboardFormatNameA(fmt,narrow,ARRAY_SIZE(narrow))!=18 ||
        narrow[0]!='S' || narrow[17]!='y' || narrow[18]) ExitProcess(11);
    narrow[4]='!';
    if (GetClipboardFormatNameA(fmt,narrow,4) || GetLastError()!=ERROR_MORE_DATA ||
        narrow[0]!='S' || narrow[1]!='h' || narrow[2]!='e' || narrow[3] || narrow[4]!='!')
        ExitProcess(12);

    if (*command=='!') {
        WCHAR child_command[]={ '@',hex_digit((fmt>>12)&15),hex_digit((fmt>>8)&15),
                                hex_digit((fmt>>4)&15),hex_digit(fmt&15),0 };
        STARTUPINFOW si={sizeof(si)};
        PROCESS_INFORMATION pi;
        DWORD code;
        if (!CreateProcessW(L"clipboard-formats-compact.exe",child_command,NULL,NULL,FALSE,0,NULL,NULL,&si,&pi))
            ExitProcess(13);
        if (WaitForSingleObject(pi.hProcess,INFINITE) || !GetExitCodeProcess(pi.hProcess,&code) || code!=42)
            ExitProcess(14);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
#endif
    ExitProcess(42);
}
