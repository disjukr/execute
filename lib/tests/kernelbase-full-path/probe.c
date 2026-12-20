/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
static const DWORD marker=0x14725836;
static UINT len(const WCHAR *s){UINT n=0;while(s[n])++n;return n;}
static BOOL eq(const WCHAR *a,const WCHAR *b) {
    do {if(*a!=*b++) return FALSE;} while(*a++);
    return TRUE;
}
static void result(const WCHAR *input,const WCHAR *expected,const WCHAR *leaf,UINT test)
{
    WCHAR out[96],*part;
    UINT n=len(expected);
    UINT offset=leaf?n-len(leaf):0;
    for(UINT i=0;i<ARRAYSIZE(out);++i)out[i]=L'!';
    SetLastError(marker);
    part=out;
    if(GetFullPathNameW(input,0,NULL,&part)!=n+1 || part ||
        GetLastError()!=marker) ExitProcess(test);
    part=out;
    if(GetFullPathNameW(input,n,out,&part)!=n+1 || part ||
        GetLastError()!=marker) ExitProcess(test);
    for(UINT i=0;i<ARRAYSIZE(out);++i)if(out[i]!=L'!')ExitProcess(test);
    part=out;
    if(GetFullPathNameW(input,n+1,out,&part)!=n || !eq(out,expected) ||
        out[n+1]!=L'!'||part!=(leaf?out+offset:NULL)||(leaf&&!eq(part,leaf))||
        GetLastError()!=marker) ExitProcess(test);
    if(GetFullPathNameW(input,n+1,out,NULL)!=n||!eq(out,expected))ExitProcess(test);
}
static void invalid(const WCHAR *input,DWORD expected,BOOL clear,UINT test)
{
    WCHAR out[]=L"untouched";
    WCHAR *part=out+1;
    SetLastError(marker);
    if(GetFullPathNameW(input,ARRAYSIZE(out),out,&part)||!eq(out,L"untouched")||
        part!=(clear?NULL:out+1)||GetLastError()!=expected)ExitProcess(test);
}
static void alias_and_limits(void)
{
    WCHAR alias[96];
    const WCHAR input[]=L"c:/alpha/../beta";
    for(UINT i=0;i<ARRAYSIZE(input);++i)((volatile WCHAR *)alias)[i]=input[i];
    WCHAR *part=alias;
    if(GetFullPathNameW(alias,ARRAYSIZE(alias),alias,&part)!=7 ||
        !eq(alias,L"c:\\beta")||part!=alias+3)ExitProcess(50);
    HANDLE heap=GetProcessHeap();
    WCHAR *large=HeapAlloc(heap,0,32768*sizeof(WCHAR)),*out=HeapAlloc(heap,0,512*sizeof(WCHAR));
    if(!large||!out)ExitProcess(51);
    large[0]=L'c';large[1]=L':';large[2]=L'\\';
    for(UINT i=3;i<32767;++i)large[i]=L'x';
    large[32767]=0;
    invalid(large,ERROR_FILENAME_EXCED_RANGE,TRUE,52);
    large[400]=0;
    if(GetFullPathNameW(large,400,out,NULL)!=401||
        GetFullPathNameW(large,401,out,&part)!=400||
        !eq(large,out)||part!=out+3)ExitProcess(53);
    if(!HeapFree(heap,0,large)||!HeapFree(heap,0,out))ExitProcess(54);
}
static void expect_variable(const WCHAR *name,const WCHAR *want,UINT error)
{
    WCHAR value[96];
    for(UINT i=0;i<ARRAYSIZE(value);++i)value[i]=L'!';
    SetLastError(marker);
    DWORD n=GetEnvironmentVariableW(name,value,ARRAYSIZE(value));
    if(want) {
        if(n!=len(want)||!eq(value,want)||value[n+1]!=L'!'||GetLastError()!=marker)ExitProcess(error);
    } else if(n||GetLastError()!=ERROR_ENVVAR_NOT_FOUND||value[0]!=L'!') ExitProcess(error);
}
typedef BOOL (WINAPI *guest_env_setter)(LPCWSTR,LPCWSTR);
static void drive_cases(WCHAR mode,guest_env_setter put)
{
    expect_variable(L"=D:",NULL,55);
    expect_variable(L"=C:",NULL,56);
    expect_variable(L"EXECUTE_TEST_DRIVE_ENV_OWNER",NULL,57);
    if(mode==L'D'){
        if(!put(L"=D:",L"D:\\Ignored"))ExitProcess(58);
        expect_variable(L"=d:",L"D:\\Ignored",59);
        result(L"d:leaf",L"D:\\Sandbox\\Other\\leaf",L"leaf",60);
        result(L"C:leaf",L"C:\\leaf",L"leaf",61);
        return;
    }
    if(!put(L"EXECUTE_TEST_DRIVE_ENV_OWNER",L"only first authored guest")||
       !put(L"=D:",L"D:\\DriveHome")||
       !put(L"=C:",L"C:\\Ignored"))ExitProcess(62);
    expect_variable(L"=d:",L"D:\\DriveHome",63);
    expect_variable(L"=c:",L"C:\\Ignored",64);
    result(L"d:leaf",L"D:\\DriveHome\\leaf",L"leaf",65);
    result(L"D:",L"D:\\DriveHome\\",NULL,66);
    result(L"c:leaf",L"C:\\Work\\Start\\leaf",L"leaf",67);
    if(!put(L"=d:",L"D:\\작업 😀\\"))ExitProcess(68);
    expect_variable(L"=D:",L"D:\\작업 😀\\",69);
    result(L"d:새.txt",L"D:\\작업 😀\\새.txt",L"새.txt",70);
    if(!put(L"=D:",L"C:\\WrongDrive"))ExitProcess(71);
    expect_variable(L"=D:",L"C:\\WrongDrive",72);
    invalid(L"D:leaf",ERROR_NOT_SUPPORTED,TRUE,73);
    if(!put(L"=D:",L"D:relative"))ExitProcess(74);
    expect_variable(L"=d:",L"D:relative",75);
    invalid(L"D:leaf",ERROR_NOT_SUPPORTED,TRUE,76);
    if(!put(L"=D:",L""))ExitProcess(77);
    expect_variable(L"=D:",L"",78);
    invalid(L"D:leaf",ERROR_NOT_SUPPORTED,TRUE,79);
    if(!put(L"=d:",NULL))ExitProcess(80);
    expect_variable(L"=D:",NULL,81);
    result(L"D:leaf",L"D:\\leaf",L"leaf",82);
    if(!put(L"=D:",L"D:\\OnlyFirstGuest"))ExitProcess(83);
    expect_variable(L"=D:",L"D:\\OnlyFirstGuest",84);
}
void start(void)
{
    const WCHAR *command=GetCommandLineW();
    WCHAR mode=command[0];
    result(L"c:/demo//./sub/../새😀.txt. ",L"c:\\demo\\새😀.txt",L"새😀.txt",10);
    result(L"x:\\..\\..\\leaf",L"x:\\leaf",L"leaf",11);
    result(L"X:\\",L"X:\\",NULL,12);
    result(L"c:/test./*",L"c:\\test\\*",L"*",13);
    result(L"\\\\server\\share\\a\\..\\..\\leaf",L"\\\\server\\share\\leaf",L"leaf",14);
    result(L"\\\\server\\share\\",L"\\\\server\\share\\",NULL,15);
    result(L"\\\\?\\UNC\\server\\share\\leaf",L"\\\\?\\UNC\\server\\share\\leaf",L"leaf",16);
    result(L"\\\\?\\d:\\dir\\.\\leaf. ",L"\\\\?\\d:\\dir\\leaf",L"leaf",17);
    if(mode==L'D') {
        result(L"leaf",L"D:\\Sandbox\\Other\\leaf",L"leaf",19);
        result(L"/rooted",L"D:\\rooted",L"rooted",20);
        result(L"d:leaf",L"D:\\Sandbox\\Other\\leaf",L"leaf",21);
        result(L"C:leaf",L"C:\\leaf",L"leaf",22);
    } else {
        result(L"foo/../leaf",L"C:\\Work\\Start\\leaf",L"leaf",23);
        result(L"\\rooted",L"C:\\rooted",L"rooted",24);
        result(L"/rooted",L"C:\\rooted",L"rooted",25);
        result(L"c:leaf",L"C:\\Work\\Start\\leaf",L"leaf",26);
        result(L"C:.",L"C:\\Work\\Start",L"Start",27);
        result(L"C:",L"C:\\Work\\Start\\",NULL,28);
        result(L"D:leaf",L"D:\\leaf",L"leaf",29);
        result(L"D:",L"D:\\",NULL,30);
    }
    invalid(NULL,marker,FALSE,31);
    invalid(L"",marker,FALSE,32);
    invalid(L"   ",marker,TRUE,33);
    invalid(L"\\\\server",ERROR_NOT_SUPPORTED,TRUE,34);
    /* Native GetFullPathNameW normalizes device strings without opening them. */
    result(L"\\\\.\\unix\\etc",L"\\\\.\\unix\\etc",L"etc",35);
    result(L"\\\\?\\GLOBALROOT\\Device\\Thing",L"\\\\?\\GLOBALROOT\\Device\\Thing",L"Thing",36);
    result(L"\\??\\C:\\path",mode==L'D' ? L"D:\\??\\C:\\path" : L"C:\\??\\C:\\path",L"path",37);
    result(L"\\\\?\\UNC\\server\\share\\..\\leaf",L"\\\\?\\UNC\\server\\leaf",L"leaf",38);
    invalid(L"C:\\folder\\AUX.txt",ERROR_NOT_SUPPORTED,TRUE,39);
    invalid(L"1:leaf",ERROR_INVALID_NAME,TRUE,40);
    result(L"\\\\?\\C:\\dir/leaf",L"\\\\?\\C:\\dir\\leaf",L"leaf",41);
    invalid(L"C:\\Folder\\COM¹.txt",ERROR_NOT_SUPPORTED,TRUE,43);
    result(L"//?/C:/leaf",L"\\\\?\\C:\\leaf",L"leaf",44);
    result(L"\\\\?\\C:\\tmp\\a\\..\\b.",L"\\\\?\\C:\\tmp\\b",L"b",85);
    result(L"\\\\?\\C:\\tmp\\..",L"\\\\?\\C:",L"C:",86);
    result(L"\\\\?\\C:\\..\\foo",L"\\\\?\\foo",L"foo",87);
    result(L"\\\\?\\C:\\tmp\\NUL",L"\\\\?\\C:\\tmp\\NUL",L"NUL",88);
    result(L"\\\\?\\C:\\..",L"\\\\?\\",NULL,89);
    result(L"\\\\?",L"\\\\?\\",NULL,90);
    result(L"\\\\.",L"\\\\.\\",NULL,91);
    result(L"\\\\.\\pipe\\..\\leaf",L"\\\\.\\leaf",L"leaf",92);
    result(L"\\\\?\\UNC\\host\\share\\a\\\\./b. ",L"\\\\?\\UNC\\host\\share\\a\\b",L"b",93);
    alias_and_limits();
    if(command[1]==L'E') {
        HMODULE kb=GetModuleHandleW(L"kernelbase.dll");
        guest_env_setter put=kb?(guest_env_setter)GetProcAddress(kb,"SetEnvironmentVariableW"):NULL;
        if(!put)ExitProcess(85);
        drive_cases(mode,put);
    }
    ExitProcess(42);
}
