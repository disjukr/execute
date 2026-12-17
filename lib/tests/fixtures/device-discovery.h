#include <setupapi.h>
#include <winhttp.h>

static void check_device_discovery(void)
{
    HMODULE setup=LoadLibraryW(L"SetupApi.dll");
    __typeof__(&SetupDiGetClassDevsA) query=(void *)required(setup,"SetupDiGetClassDevsA");
    __typeof__(&SetupDiEnumDeviceInfo) enumerate=(void *)required(setup,"SetupDiEnumDeviceInfo");
    __typeof__(&SetupDiEnumDeviceInterfaces) interfaces=(void *)required(setup,"SetupDiEnumDeviceInterfaces");
    __typeof__(&SetupDiDestroyDeviceInfoList) destroy=(void *)required(setup,"SetupDiDestroyDeviceInfoList");
    HDEVINFO devices=query(NULL,NULL,NULL,DIGCF_ALLCLASSES|DIGCF_PRESENT);
    SP_DEVINFO_DATA device={.cbSize=sizeof(device)};
    SP_DEVICE_INTERFACE_DATA iface={.cbSize=sizeof(iface)};
    const GUID hid={0x4d1e55b2,0xf16f,0x11cf,{0x88,0xcb,0,0x11,0x11,0,0,0x30}};
    if (devices==INVALID_HANDLE_VALUE || query(NULL,NULL,NULL,0)!=INVALID_HANDLE_VALUE ||
        GetLastError()!=ERROR_INVALID_PARAMETER || enumerate(devices,0,&device) ||
        GetLastError()!=ERROR_NO_MORE_ITEMS || interfaces(devices,NULL,&hid,0,&iface) ||
        GetLastError()!=ERROR_NO_MORE_ITEMS || !destroy(devices) || destroy(devices) ||
        GetLastError()!=ERROR_INVALID_HANDLE || !FreeLibrary(setup)) ExitProcess(2181);

    HMODULE http=LoadLibraryW(L"WinHttp.dll");
    __typeof__(&WinHttpGetIEProxyConfigForCurrentUser) proxy=(void *)required(http,"WinHttpGetIEProxyConfigForCurrentUser");
    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG config;
    if (proxy(NULL) || GetLastError()!=ERROR_INVALID_PARAMETER || !proxy(&config) || !config.fAutoDetect ||
        config.lpszAutoConfigUrl || config.lpszProxy || config.lpszProxyBypass || !FreeLibrary(http)) ExitProcess(2182);
}
