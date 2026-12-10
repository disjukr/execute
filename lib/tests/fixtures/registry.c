#include <windows.h>

#ifndef EXECUTE_REGISTRY_NOOP
static BOOL expect_absent_provider(void)
{
    const WCHAR *command=GetCommandLineW(), *last=command;
    for (const WCHAR *p=command; *p; ++p) if (*p==L' ') last=p+1;
    const WCHAR expected[]=L"absent";
    for (unsigned i=0;i<sizeof(expected)/sizeof(WCHAR);++i)
        if (last[i]!=expected[i]) return FALSE;
    return TRUE;
}
#endif

void start(void)
{
#ifdef EXECUTE_REGISTRY_NOOP
    ExitProcess(42);
#else
    HKEY key = NULL, nested = NULL;
    DWORD type = 0, bytes = 0, data = 0;
    LSTATUS err;
    static const WCHAR unicode[] = {0xfeff, L'A', L'B', L'C', 0};
    INT flags = IS_TEXT_UNICODE_SIGNATURE;
    if (!IsTextUnicode(unicode,sizeof(unicode),&flags) || flags!=IS_TEXT_UNICODE_SIGNATURE)
        ExitProcess(18);

    err=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"Software\\ExecuteRegistryFixture",0,
                      KEY_READ | KEY_WOW64_32KEY,&key);
    if (expect_absent_provider()) {
        if (err!=ERROR_INVALID_HANDLE || key) ExitProcess(19);
        if (RegQueryValueExW(HKEY_LOCAL_MACHINE,L"Counter",0,&type,NULL,&bytes)!=ERROR_INVALID_HANDLE)
            ExitProcess(20);
        if (RegSetValueExW(HKEY_LOCAL_MACHINE,L"Counter",0,REG_DWORD,(const BYTE *)&data,sizeof(data))
            !=ERROR_INVALID_HANDLE) ExitProcess(21);
        ExitProcess(42);
    }
    if(err || !key) ExitProcess(10);
    if(RegOpenKeyExW(key,L"Nested",0,KEY_QUERY_VALUE,&nested) || !nested) ExitProcess(11);
    if(RegQueryValueExW(nested,L"Counter",0,&type,NULL,&bytes) || type!=REG_DWORD || bytes!=4) ExitProcess(12);
    bytes=2;
    if(RegQueryValueExW(nested,L"Counter",0,&type,(BYTE *)&data,&bytes)!=ERROR_MORE_DATA ||
       bytes!=4 || data!=0) ExitProcess(13);
    if(RegQueryValueExW(nested,L"Counter",0,&type,(BYTE *)&data,&bytes) || data!=0x12345678) ExitProcess(14);
    if(RegQueryValueExW(nested,L"Missing",0,&type,NULL,&bytes)!=ERROR_FILE_NOT_FOUND) ExitProcess(15);
    if(RegCloseKey(nested) || RegCloseKey(key) || RegCloseKey(nested)!=ERROR_INVALID_HANDLE) ExitProcess(16);
    if(RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"Software\\ExecuteRegistryFixture",0,
                     KEY_SET_VALUE,&key)!=ERROR_ACCESS_DENIED) ExitProcess(17);
    ExitProcess(42);
#endif
}
