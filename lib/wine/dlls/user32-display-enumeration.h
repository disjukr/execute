/* The compact display only has its current, non-interlaced SDR mode. */
static BOOL primary_display_info(MONITORINFOEXW *monitor)
{
    monitor->cbSize=sizeof(*monitor);
    const HMONITOR handle=MonitorFromPoint((POINT){0,0},MONITOR_DEFAULTTOPRIMARY);
    return handle && GetMonitorInfoW(handle,(MONITORINFO *)monitor);
}

static void copy_display_field(WCHAR *out,const WCHAR *src,UINT capacity)
{
    UINT i=0;
    while (i+1<capacity && src[i]) { out[i]=src[i]; ++i; }
    while (i<capacity) out[i++]=0;
}

BOOL WINAPI EnumDisplayDevicesW(LPCWSTR device,DWORD index,DISPLAY_DEVICEW *info,DWORD flags)
{
    if (!info || !info->cb || index) return FALSE;
    MONITORINFOEXW monitor;
    if (!primary_display_info(&monitor)) return FALSE;
    const BOOL target=device && *device;
    if (target && CompareStringOrdinal(device,-1,monitor.szDevice,-1,TRUE)!=CSTR_EQUAL) return FALSE;
    if (info->cb>=FIELD_OFFSET(DISPLAY_DEVICEW,DeviceString)) {
        copy_display_field(info->DeviceName,monitor.szDevice,ARRAYSIZE(info->DeviceName));
        if (target) {
            WCHAR *end=info->DeviceName;
            while (*end) ++end;
            if (end-info->DeviceName<ARRAYSIZE(info->DeviceName))
                copy_display_field(end,L"\\Monitor0",ARRAYSIZE(info->DeviceName)-(end-info->DeviceName));
        }
    }
    if (info->cb>=FIELD_OFFSET(DISPLAY_DEVICEW,StateFlags))
        copy_display_field(info->DeviceString,target ? L"Execute Monitor" : L"Execute Display",ARRAYSIZE(info->DeviceString));
    if (info->cb>=FIELD_OFFSET(DISPLAY_DEVICEW,DeviceID))
        info->StateFlags=target ? DISPLAY_DEVICE_ACTIVE|DISPLAY_DEVICE_ATTACHED :
            DISPLAY_DEVICE_ATTACHED_TO_DESKTOP|DISPLAY_DEVICE_PRIMARY_DEVICE;
    if (info->cb>=FIELD_OFFSET(DISPLAY_DEVICEW,DeviceKey)) info->DeviceID[0]=0;
    if (info->cb>=sizeof(*info)) info->DeviceKey[0]=0;
    return TRUE;
}

BOOL WINAPI EnumDisplaySettingsExW(LPCWSTR device,DWORD mode,DEVMODEW *settings,DWORD flags)
{
    UINT base=FIELD_OFFSET(DEVMODEW,dmICMMethod);
    if (!settings || settings->dmSize<base || (flags & ~(EDS_RAWMODE|EDS_ROTATEDMODE)) ||
        (mode && mode!=ENUM_CURRENT_SETTINGS && mode!=ENUM_REGISTRY_SETTINGS))
        return FALSE;
    MONITORINFOEXW monitor;
    if (!primary_display_info(&monitor) ||
        (device && *device && CompareStringOrdinal(device,-1,monitor.szDevice,-1,TRUE)!=CSTR_EQUAL))
        return FALSE;
    copy_display_field(settings->dmDeviceName,monitor.szDevice,ARRAYSIZE(settings->dmDeviceName));
    settings->dmSpecVersion=DM_SPECVERSION;
    settings->dmDriverVersion=DM_SPECVERSION;
    settings->dmSize=base;
    settings->dmDriverExtra=0;
    settings->dmFields=DM_POSITION|DM_DISPLAYORIENTATION|DM_DISPLAYFIXEDOUTPUT|DM_BITSPERPEL|
        DM_PELSWIDTH|DM_PELSHEIGHT|DM_DISPLAYFLAGS|DM_DISPLAYFREQUENCY;
    settings->dmPosition=(POINTL){monitor.rcMonitor.left,monitor.rcMonitor.top};
    settings->dmDisplayOrientation=DMDO_DEFAULT;
    settings->dmDisplayFixedOutput=DMDFO_DEFAULT;
    settings->dmBitsPerPel=32;
    settings->dmPelsWidth=monitor.rcMonitor.right-monitor.rcMonitor.left;
    settings->dmPelsHeight=monitor.rcMonitor.bottom-monitor.rcMonitor.top;
    settings->dmDisplayFlags=0;
    settings->dmDisplayFrequency=0; /* Variable browser refresh, no fixed rate. */
    return TRUE;
}
