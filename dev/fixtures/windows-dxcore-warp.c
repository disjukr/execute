/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#define INITGUID
#include "windows-graphics-probe.h"
#include "../../lib/process/warp-kmt-abi.h"
#include <dxcore.h>

typedef HRESULT (WINAPI *create_adapter_factory_fn)(REFIID, void **);

static void require_success(HRESULT result, DWORD phase)
{
    if (FAILED(result)) ExitProcess((phase << 24) | ((DWORD)result & 0xffffff));
}

void start(void)
{
    HMODULE warp = load_system_library(L"d3d10warp.dll");
    if (!warp) ExitProcess(0x01000000 | GetLastError());
    HMODULE core = load_system_library(L"dxcore.dll");
    if (!core) ExitProcess(0x02000000 | GetLastError());
    /* DXGI looks these up by name on GDI32; the implementation belongs
     * to the already loaded DXCore, including its notification state. */
    HMODULE gdi = LoadLibraryW(L"gdi32.dll");
    if (!gdi) ExitProcess(0x11000000);
    static const struct { const char *name; WORD ordinal; } routes[] = {
        { "D3DKMTCreateAllocation", 1 },
        { "D3DKMTMakeResident", 101 },
        { "D3DKMTRegisterTrimNotification", 133 },
        { "D3DKMTUnregisterTrimNotification", 134 },
    };
    for (unsigned i = 0; i < ARRAYSIZE(routes); i++) {
        FARPROC target = GetProcAddress(core, MAKEINTRESOURCEA(routes[i].ordinal));
        if (!target || GetProcAddress(gdi, routes[i].name) != target)
            ExitProcess(0x12000000 | routes[i].ordinal);
    }
    create_adapter_factory_fn create = (void *)GetProcAddress(core, "DXCoreCreateAdapterFactory");
    if (!create) ExitProcess(0x03000000 | GetLastError());

    IDXCoreAdapterFactory *factory = NULL;
    require_success(create(&IID_IDXCoreAdapterFactory, (void **)&factory), 4);
    const LUID expected = {EXECUTE_WARP_LUID, 0};
    IDXCoreAdapter *adapter = NULL;
    require_success(IDXCoreAdapterFactory_GetAdapterByLuid(factory, &expected,
        &IID_IDXCoreAdapter, (void **)&adapter), 5);
    IDXCoreAdapterFactory_Release(factory);

    LUID actual;
    require_success(IDXCoreAdapter_GetProperty(adapter, InstanceLuid, sizeof(actual), &actual), 6);
    if (actual.LowPart != expected.LowPart || actual.HighPart != expected.HighPart) ExitProcess(7);
    DXCoreHardwareID hardware;
    require_success(IDXCoreAdapter_GetProperty(adapter, HardwareID, sizeof(hardware), &hardware), 8);
    if (hardware.vendorID != EXECUTE_WARP_VENDOR_ID || hardware.deviceID != EXECUTE_WARP_DEVICE_ID) ExitProcess(9);
    BOOLEAN is_hardware;
    require_success(IDXCoreAdapter_GetProperty(adapter, IsHardware, sizeof(is_hardware), &is_hardware), 10);
    if (is_hardware) ExitProcess(11);

    IDXCoreAdapter_Release(adapter);
    FreeLibrary(core);
    FreeLibrary(warp);
    ExitProcess(42);
}
