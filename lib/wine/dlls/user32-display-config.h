#include "../../process/warp-kmt-abi.h"

__declspec(dllimport) LONG WINAPI D3DKMTOpenAdapterFromLuid(void *);
__declspec(dllimport) LONG WINAPI D3DKMTCloseAdapter(void *);

static LONG warp_display_adapter_info(DISPLAYCONFIG_DEVICE_INFO_HEADER *packet)
{
    enum { adapter_info_size=0x808, adapter_metadata_size=0x32c };
    if (packet->size!=adapter_info_size || packet->id!=UINT_MAX) return ERROR_INVALID_PARAMETER;
    if (packet->adapterId.LowPart!=EXECUTE_WARP_LUID || packet->adapterId.HighPart)
        return ERROR_GEN_FAILURE;
    struct execute_warp_open_adapter opened={EXECUTE_WARP_LUID,0,0};
    if (D3DKMTOpenAdapterFromLuid(&opened) || D3DKMTCloseAdapter(&opened.handle))
        return ERROR_GEN_FAILURE;

    /* Native DXGI requests separate display and render descriptors even
     * for the render-only adapter. The name resolves only in the guest
     * KMT adapter namespace and does not attach the browser output. */
    BYTE *data=(BYTE *)(packet+1);
    for (UINT i=0;i<adapter_info_size-sizeof(*packet);i++) data[i]=0;
    static const WCHAR description[]=L"Microsoft Basic Render Driver";
    static const WCHAR device_name[]=L"" EXECUTE_WARP_DEVICE_NAME;
    for (UINT i=0;i<2;i++) {
        BYTE *record=data+i*adapter_metadata_size;
        DWORD *attributes=(DWORD *)record;
        attributes[0]=3; /* Render-only software bus type. */
        attributes[1]=EXECUTE_WARP_VENDOR_ID;
        attributes[2]=EXECUTE_WARP_DEVICE_ID;
        attributes[6]=3200; /* WARP adapter driver metadata version. */
        WCHAR *name=(WCHAR *)(record+28);
        for (UINT j=0;j<ARRAYSIZE(description);j++) name[j]=description[j];
        WCHAR *path=(WCHAR *)(record+0x11c);
        for (UINT j=0;j<ARRAYSIZE(device_name);j++) path[j]=device_name[j];
    }
    return ERROR_SUCCESS;
}

/* The browser exposes one SDR output. Match the nonzero LUID assigned by
 * the compact DXGI factory and source zero's existing monitor name. */
LONG WINAPI DisplayConfigGetDeviceInfo(DISPLAYCONFIG_DEVICE_INFO_HEADER *packet)
{
    if (!packet || packet->size<sizeof(*packet)) return ERROR_GEN_FAILURE;
    if ((LONG)packet->type==-21) return warp_display_adapter_info(packet);
    const BOOL source=packet->type==DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
    const BOOL target=packet->type==DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
    const BOOL advanced=packet->type==DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO;
    const BOOL white=packet->type==DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
    ULONG size;
    if (source) size=sizeof(DISPLAYCONFIG_SOURCE_DEVICE_NAME);
    else if (target) size=sizeof(DISPLAYCONFIG_TARGET_DEVICE_NAME);
    else if (advanced) size=sizeof(DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO);
    else if (white) size=sizeof(DISPLAYCONFIG_SDR_WHITE_LEVEL);
    else return ERROR_INVALID_PARAMETER;
    if (packet->size<size) return ERROR_INVALID_PARAMETER;
    if (packet->adapterId.LowPart!=1 || packet->adapterId.HighPart || packet->id)
        return ERROR_GEN_FAILURE;
    MONITORINFOEXW monitor;
    monitor.cbSize=sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromPoint((POINT){0,0},MONITOR_DEFAULTTOPRIMARY),(MONITORINFO *)&monitor))
        return ERROR_GEN_FAILURE;

    if (source) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME *out=(void *)packet;
        for (UINT i=0;i<ARRAY_SIZE(out->viewGdiDeviceName);i++) out->viewGdiDeviceName[i]=monitor.szDevice[i];
    } else if (target) {
        DISPLAYCONFIG_TARGET_DEVICE_NAME *out=(void *)packet;
        out->flags.value=0;
        out->outputTechnology=DISPLAYCONFIG_OUTPUT_TECHNOLOGY_OTHER;
        out->edidManufactureId=out->edidProductCodeId=0;
        out->connectorInstance=0;
        static const WCHAR friendly[]=L"Display1";
        for (UINT i=0;i<ARRAY_SIZE(out->monitorFriendlyDeviceName);i++)
            out->monitorFriendlyDeviceName[i]=i<ARRAY_SIZE(friendly) ? friendly[i] : 0;
        for (UINT i=0;i<ARRAY_SIZE(out->monitorDevicePath);i++) out->monitorDevicePath[i]=0;
    } else if (advanced) {
        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO *out=(void *)packet;
        out->value=0;
        out->colorEncoding=DISPLAYCONFIG_COLOR_ENCODING_RGB;
        out->bitsPerColorChannel=8;
    } else {
        DISPLAYCONFIG_SDR_WHITE_LEVEL *out=(void *)packet;
        out->SDRWhiteLevel=1000; /* SDR reference white, 80 nits. */
    }
    return ERROR_SUCCESS;
}

BOOL WINAPI ExecuteIsShellManagedWindow(HWND hwnd)
{
    if (!IsWindow(hwnd)) SetLastError(ERROR_INVALID_PARAMETER);
    /* This desktop creates ordinary guest HWNDs. Browser shell controls
     * are outside the guest USER handle namespace. */
    return FALSE;
}

struct window_composition_attribute_data {
    DWORD attribute;
    void *data;
    UINT size;
};

static unsigned window_attribute_setting(DWORD attribute)
{
    switch (attribute) {
    case 3: return GUI_DWM_DISABLE_TRANSITIONS; /* WCA_TRANSITIONS_FORCEDISABLED */
    case 6: return GUI_DWM_NONCLIENT_RTL;       /* WCA_NONCLIENT_RTL_LAYOUT */
    case 13: return GUI_DWM_EXCLUDED_FROM_PEEK; /* WCA_EXCLUDED_FROM_LIVEPREVIEW */
    case 16: return GUI_DWM_DISALLOW_PEEK;      /* WCA_DISALLOW_PEEK */
    case 17: return GUI_DWM_CLOAK;             /* WCA_CLOAK */
    case 26: return GUI_DWM_DARK_MODE;         /* WCA_USEDARKMODECOLORS */
    default: return 0;
    }
}

BOOL WINAPI GetWindowCompositionAttribute(HWND hwnd,struct window_composition_attribute_data *attribute)
{
    if (!attribute || !attribute->data) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!IsWindow(hwnd)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    unsigned setting=window_attribute_setting(attribute->attribute);
    unsigned value[4]={0},size=sizeof(BOOL);
    if (attribute->attribute==18) setting=GUI_DWM_CLOAK; /* WCA_CLOAKED */
    if (attribute->attribute==8 || attribute->attribute==19) size=sizeof(value);
    if (attribute->size!=size) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (attribute->attribute==8) {
        if (!GuiRequest(hwnd,GUI_DWM_FRAME_BOUNDS,0,value)) goto unsupported;
    } else if (attribute->attribute==19) {
        DWORD error=GuiRequest(hwnd,GUI_DWM_ACCENT,0,value);
        if (error) { SetLastError(error); return FALSE; }
    } else if (!setting || !GuiRequest(hwnd,GUI_DWM_GET_SETTING,setting,value)) goto unsupported;
    for (UINT i=0;i<size/sizeof(DWORD);i++) ((DWORD *)attribute->data)[i]=value[i];
    return TRUE;
unsupported:
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

BOOL WINAPI SetWindowCompositionAttribute(HWND hwnd,const struct window_composition_attribute_data *attribute)
{
    if (!attribute || !attribute->data) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!IsWindow(hwnd)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (attribute->attribute==19) { /* WCA_ACCENT_POLICY */
        DWORD error=attribute->size==4*sizeof(DWORD) ? GuiRequest(hwnd,GUI_DWM_ACCENT,1,attribute->data) :
                                                     ERROR_INVALID_PARAMETER;
        if (error) SetLastError(error);
        return !error;
    }
    unsigned operation=window_attribute_setting(attribute->attribute);
    if (!operation) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (attribute->size!=sizeof(BOOL)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (GuiRequest(hwnd,operation,!!*(const BOOL *)attribute->data,NULL)) return TRUE;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
