/* The browser exposes one SDR output. Match the nonzero LUID assigned by
 * the compact DXGI factory and source zero's existing monitor name. */
LONG WINAPI DisplayConfigGetDeviceInfo(DISPLAYCONFIG_DEVICE_INFO_HEADER *packet)
{
    if (!packet || packet->size<sizeof(*packet)) return ERROR_GEN_FAILURE;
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
    const void *data;
    UINT size;
};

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
    unsigned operation;
    switch (attribute->attribute) {
    case 3: operation=GUI_DWM_DISABLE_TRANSITIONS; break; /* WCA_TRANSITIONS_FORCEDISABLED */
    case 6: operation=GUI_DWM_NONCLIENT_RTL; break;       /* WCA_NONCLIENT_RTL_LAYOUT */
    case 13: operation=GUI_DWM_EXCLUDED_FROM_PEEK; break; /* WCA_EXCLUDED_FROM_LIVEPREVIEW */
    case 16: operation=GUI_DWM_DISALLOW_PEEK; break;      /* WCA_DISALLOW_PEEK */
    case 17: operation=GUI_DWM_CLOAK; break;             /* WCA_CLOAK */
    case 26: operation=GUI_DWM_DARK_MODE; break;         /* WCA_USEDARKMODECOLORS */
    default:
        /* ACCENT_ENABLE_HOSTBACKDROP requires a composition brush capable
         * of sampling the desktop behind the guest HWND. */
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
