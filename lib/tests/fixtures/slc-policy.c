#include <windows.h>
#include <winternl.h>
#include <slerror.h>
#ifndef SL_E_VALUE_NOT_FOUND
#define SL_E_VALUE_NOT_FOUND ((HRESULT)0xc004f012)
#endif

__declspec(dllimport) HRESULT WINAPI SLGetWindowsInformationDWORD(LPCWSTR,DWORD *);
__declspec(dllimport) NTSTATUS WINAPI NtQueryLicenseValue(const UNICODE_STRING *,ULONG *,void *,ULONG,ULONG *);

void start(void)
{
    DWORD value=0x12345678;
    if (SLGetWindowsInformationDWORD(NULL,&value)!=E_INVALIDARG ||
        SLGetWindowsInformationDWORD(L"Test",NULL)!=E_INVALIDARG ||
        SLGetWindowsInformationDWORD(L"",&value)!=(HRESULT)SL_E_RIGHT_NOT_GRANTED)
        ExitProcess(1);
    if (SLGetWindowsInformationDWORD(L"Unknown-Test-Policy",&value)!=SL_E_VALUE_NOT_FOUND || value!=0x12345678)
        ExitProcess(2);
    if (SLGetWindowsInformationDWORD(L"Kernel-MUI-Language-Allowed",&value)!=(HRESULT)SL_E_DATATYPE_MISMATCHED ||
            value!=0x12345678) ExitProcess(3);
    if (SLGetWindowsInformationDWORD(L"kernel-mui-number-allowed",&value)!=S_OK || value!=1000)
        ExitProcess(4);

    WCHAR key[]=L"Kernel-MUI-Language-Allowed-extra";
    UNICODE_STRING name={sizeof(L"Kernel-MUI-Language-Allowed")-2,sizeof(key),key};
    ULONG type=0,bytes=0;
    if ((ULONG)NtQueryLicenseValue(&name,&type,NULL,0,&bytes)!=0xc0000023 ||
        type!=REG_SZ || bytes!=sizeof(L"EMPTY")) ExitProcess(5);
    WCHAR result[6];
    if (NtQueryLicenseValue(&name,NULL,result,sizeof(result),&bytes)!=0 ||
        result[0]!='E' || result[4]!='Y' || result[5] || bytes!=sizeof(result)) ExitProcess(6);
    name.Length=0;
    if ((ULONG)NtQueryLicenseValue(&name,&type,result,sizeof(result),&bytes)!=0xc000000d) ExitProcess(7);
    ExitProcess(42);
}
