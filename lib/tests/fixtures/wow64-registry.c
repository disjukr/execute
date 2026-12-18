#include <windows.h>

void start(void)
{
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,L"Software\\Fixture",0,KEY_READ|KEY_SET_VALUE,&key)) ExitProcess(1);
    WCHAR name[8];
    char narrow[8];
    if (RegEnumKeyW(key,0,name,5)!=ERROR_MORE_DATA ||
        RegEnumKeyW(key,0,name,6) || lstrcmpW(name,L"Child") ||
        RegEnumKeyA(key,0,narrow,6) || lstrcmpA(narrow,"Child") ||
        RegEnumKeyW(key,1,name,8)!=ERROR_NO_MORE_ITEMS) ExitProcess(2);
    LONG bytes=sizeof(name);
    if (RegQueryValueW(key,NULL,name,&bytes) || bytes!=2 || name[0]) ExitProcess(3);
    if (RegSetValueA(key,NULL,REG_BINARY,"no",3)!=ERROR_INVALID_PARAMETER ||
        RegSetValueW(key,NULL,REG_SZ,L"Wide",0)) ExitProcess(4);
    bytes=sizeof(narrow);
    if (RegQueryValueA(key,NULL,narrow,&bytes) || bytes!=5 || lstrcmpA(narrow,"Wide")) ExitProcess(5);
    if (RegSetValueA(key,"Child",REG_SZ,"abc",0)) ExitProcess(6);
    bytes=sizeof(name);
    if (RegQueryValueW(key,L"Child",name,&bytes) || bytes!=8 || lstrcmpW(name,L"abc")) ExitProcess(7);
    if (RegCloseKey(key)) ExitProcess(8);
    ExitProcess(42);
}
