#include <windows.h>
#include <objbase.h>
#include <roapi.h>

HRESULT WINAPI ExecuteClaimComApartmentFixture(void);

static void check(BOOL value,UINT code) { if (!value) ExitProcess(code); }
static void expect(HRESULT status,APTTYPE type,UINT code)
{
    APTTYPE apt=APTTYPE_NA;
    APTTYPEQUALIFIER qualifier=APTTYPEQUALIFIER_APPLICATION_STA;
    check(CoGetApartmentType(&apt,&qualifier)==status &&
          apt==type && qualifier==APTTYPEQUALIFIER_NONE,code);
}
static void rejected(UINT code)
{
    APTTYPE apt=APTTYPE_NA;
    APTTYPEQUALIFIER qualifier=APTTYPEQUALIFIER_APPLICATION_STA;
    check(CoGetApartmentType(&apt,&qualifier)==E_NOTIMPL &&
          apt==APTTYPE_NA && qualifier==APTTYPEQUALIFIER_APPLICATION_STA,code);
}
static DWORD WINAPI unclaimed_participant(void *unused)
{
    check(ExecuteClaimComApartmentFixture()==E_NOTIMPL,91);
    check(CoInitializeEx(NULL,COINIT_APARTMENTTHREADED)==E_NOTIMPL,92);
    check(RoInitialize(RO_INIT_MULTITHREADED)==E_NOTIMPL,93);
    rejected(94);
    CoUninitialize();
    RoUninitialize();
    return 42;
}

void start(void)
{
    rejected(1);
    check(CoInitializeEx(NULL,COINIT_MULTITHREADED)==E_NOTIMPL &&
          RoInitialize(RO_INIT_SINGLETHREADED)==E_NOTIMPL,2);
    check(ExecuteClaimComApartmentFixture()==S_OK &&
          ExecuteClaimComApartmentFixture()==S_FALSE,3);
    expect(CO_E_NOTINITIALIZED,APTTYPE_CURRENT,4);
    check(CoGetApartmentType(NULL,NULL)==E_INVALIDARG &&
          CoInitializeEx((void *)1,COINIT_APARTMENTTHREADED)==E_INVALIDARG &&
          CoInitializeEx(NULL,0x100)==E_INVALIDARG,5);

    check(CoInitializeEx(NULL,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE)==S_OK,6);
    expect(S_OK,APTTYPE_MAINSTA,7);
    check(RoInitialize(RO_INIT_SINGLETHREADED)==S_FALSE &&
          CoInitializeEx(NULL,COINIT_APARTMENTTHREADED|COINIT_SPEED_OVER_MEMORY)==S_FALSE,8);
    check(CoInitializeEx(NULL,COINIT_MULTITHREADED)==RPC_E_CHANGED_MODE &&
          RoInitialize(RO_INIT_MULTITHREADED)==RPC_E_CHANGED_MODE,9);
    CoUninitialize();
    RoUninitialize();
    expect(S_OK,APTTYPE_MAINSTA,10);

    const WCHAR *cmd=GetCommandLineW();
    while (*cmd) ++cmd;
    if (cmd[-1]==L'1') {
        DWORD status;
        HANDLE thread=CreateThread(NULL,0,unclaimed_participant,NULL,0,NULL);
        check(thread && WaitForSingleObject(thread,5000)==WAIT_OBJECT_0 &&
              GetExitCodeThread(thread,&status) && status==42 && CloseHandle(thread),11);
        expect(S_OK,APTTYPE_MAINSTA,12);
    }

    /* All successful Co/Ro calls share the same balanced explicit lease. */
    RoUninitialize();
    expect(CO_E_NOTINITIALIZED,APTTYPE_CURRENT,13);
    CoUninitialize();
    expect(CO_E_NOTINITIALIZED,APTTYPE_CURRENT,14);
    check(RoInitialize(RO_INIT_MULTITHREADED)==S_OK,15);
    expect(S_OK,APTTYPE_MTA,16);
    check(CoInitializeEx(NULL,COINIT_MULTITHREADED|COINIT_DISABLE_OLE1DDE)==S_FALSE &&
          RoInitialize(RO_INIT_SINGLETHREADED)==RPC_E_CHANGED_MODE,17);
    RoUninitialize();
    expect(S_OK,APTTYPE_MTA,18);
    CoUninitialize();
    expect(CO_E_NOTINITIALIZED,APTTYPE_CURRENT,19);
    check(CoInitializeEx(NULL,COINIT_APARTMENTTHREADED)==S_OK,20);
    expect(S_OK,APTTYPE_MAINSTA,21);
    CoUninitialize();
    expect(CO_E_NOTINITIALIZED,APTTYPE_CURRENT,22);
    ExitProcess(42);
}
