/* SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <urlmon.h>

static DWORD check_zones(void)
{
    HMODULE urlmon=LoadLibraryW(L"urlmon.dll");
    HRESULT (WINAPI *create)(IServiceProvider *,IInternetSecurityManager **,DWORD)=
        urlmon ? (void *)GetProcAddress(urlmon,"CoInternetCreateSecurityManager") : NULL;
    IInternetSecurityManager *mgr;
    if (!create || create(NULL,NULL,0)!=E_INVALIDARG || create(NULL,&mgr,0)!=S_OK || !mgr) return 1;
    DWORD zone=99;
    const WCHAR *local=L"file:///C:/Program%20Files/Test.dll";
    if (IInternetSecurityManager_MapUrlToZone(mgr,NULL,&zone,0)!=E_INVALIDARG || zone!=URLZONE_INVALID ||
        IInternetSecurityManager_MapUrlToZone(mgr,local,NULL,0)!=E_INVALIDARG) return 2;
    if (IInternetSecurityManager_MapUrlToZone(mgr,local,&zone,0)!=S_OK ||
        zone!=URLZONE_LOCAL_MACHINE) return 3;
    if (IInternetSecurityManager_MapUrlToZone(mgr,L"file:///C:/Download.dll",&zone,0)!=S_OK ||
        zone!=URLZONE_INTERNET) return 4;
    if (IInternetSecurityManager_MapUrlToZone(mgr,local,&zone,MUTZ_ENFORCERESTRICTED)!=S_OK ||
        zone!=URLZONE_UNTRUSTED) return 5;
    const WCHAR *bad[]={L"file:///C:/Unknown",L"file:///C:/Denied",L"file:///C:/Bogus",
                        L"file:///C:/Folder",L"file://example.test/C:/Remote",L"file:///C:/File:stream"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        zone=URLZONE_LOCAL_MACHINE;
        if (SUCCEEDED(IInternetSecurityManager_MapUrlToZone(mgr,bad[i],&zone,0)) ||
            zone!=URLZONE_INVALID) return 6+i;
    }
    const DWORD no_saved=MUTZ_NOSAVEDFILECHECK;
    if (IInternetSecurityManager_MapUrlToZone(mgr,L"file:///c:/Program Files/Logo.png",&zone,no_saved)!=S_OK ||
        zone!=URLZONE_LOCAL_MACHINE) return 13;
    if (IInternetSecurityManager_MapUrlToZone(mgr,L"file:///C:/Download.dll",&zone,
        no_saved|MUTZ_REQUIRESAVEDFILECHECK)!=S_OK || zone!=URLZONE_INTERNET) return 14;
    if (SUCCEEDED(IInternetSecurityManager_MapUrlToZone(mgr,L"file:///D:/Remote",&zone,no_saved)) ||
        zone!=URLZONE_INVALID) return 15;
    if (SUCCEEDED(IInternetSecurityManager_MapUrlToZone(mgr,L"file:///C:/Name:stream",&zone,no_saved)) ||
        zone!=URLZONE_INVALID) return 16;
    if (SUCCEEDED(IInternetSecurityManager_MapUrlToZone(mgr,L"file:///G:/Unknown",&zone,no_saved)) ||
        zone!=URLZONE_INVALID) return 17;
    return IInternetSecurityManager_Release(mgr) ? 12 : 42;
}

#ifdef _WIN64
DWORD WINAPI start(void) { return check_zones(); }
#else
void start(void) { ExitProcess(check_zones()); }
#endif
