#include <windows.h>

void start(void)
{
#ifdef EXECUTE_REGISTRY_NOOP
    ExitProcess(42);
#else
    HKEY key = NULL, nested = NULL;
    DWORD type = 0, bytes = 0, data = 0;
    LSTATUS err;

    err=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"Software\\ExecuteRegistryFixture",0,
                      KEY_READ | KEY_WOW64_32KEY,&key);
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
