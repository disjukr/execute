/* Reference SIDs returned by Windows userenv for the names below. */
static void check_package_sid(void)
{
    static const DWORD latin[]={1842464667u,3622656371u,3545490353u,1354195717u,
                                3149281726u,3798525690u,2516141300u};
    static const DWORD korean[]={3840519961u,3918183164u,3909402535u,21334111u,
                                 3178738870u,3283685297u,1685675996u};
    static const WCHAR *names[]={L"Execute.Test_1234",L"execute.test_1234",L"Win\ud55c\uae00"};
    HMODULE env=LoadLibraryW(L"userenv.dll");
    HRESULT (WINAPI *derive)(PCWSTR,PSID *)=(void *)required(env,"DeriveAppContainerSidFromAppContainerName");
    PVOID (WINAPI *release)(PSID)=(void *)required(GetModuleHandleW(L"advapi32.dll"),"FreeSid");
    PSID sid=NULL;
    for (unsigned i=0;i<ARRAYSIZE(names);i++) {
        if (derive(names[i],&sid)!=S_OK || !sid) ExitProcess(2340);
        const DWORD *words=sid, *expected=i==2 ? korean : latin;
        if (words[0]!=0x0801 || words[1]!=0x0f000000 || words[2]!=2) ExitProcess(2341);
        for (unsigned j=0;j<7;j++) if (words[j+3]!=expected[j]) ExitProcess(2342);
        if (release(sid)) ExitProcess(2343);
    }
    WCHAR limit[66];
    for (unsigned i=0;i<65;i++) limit[i]='A';
    limit[65]=0;
    sid=(PSID)7;
    if (derive(L"",&sid)!=E_INVALIDARG || sid!=(PSID)7 ||
        derive(limit,&sid)!=E_INVALIDARG || sid!=(PSID)7) ExitProcess(2344);
    limit[64]=0;
    if (derive(limit,&sid)!=S_OK || !sid || release(sid) || !FreeLibrary(env)) ExitProcess(2345);
}
