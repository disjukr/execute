/* Display path construction follows Wine win32u/sysparams.c. The browser
 * exposes one active SDR source and target under the compact DXGI LUID. */
static BOOL valid_display_config_flags(UINT32 flags)
{
    const UINT32 query=flags & ~QDC_VIRTUAL_MODE_AWARE;
    return query==QDC_ALL_PATHS || query==QDC_ONLY_ACTIVE_PATHS || query==QDC_DATABASE_CURRENT;
}

LONG WINAPI GetDisplayConfigBufferSizes(UINT32 flags,UINT32 *paths,UINT32 *modes)
{
    if (!paths || !modes) return ERROR_INVALID_PARAMETER;
    *paths=0;
    if (!valid_display_config_flags(flags)) return ERROR_INVALID_PARAMETER;
    MONITORINFOEXW monitor;
    if (!primary_display_info(&monitor)) {
        *modes=0;
        return ERROR_SUCCESS;
    }
    *paths=1;
    *modes=flags & QDC_VIRTUAL_MODE_AWARE ? 3 : 2;
    return ERROR_SUCCESS;
}

LONG WINAPI QueryDisplayConfig(UINT32 flags,UINT32 *paths_count,DISPLAYCONFIG_PATH_INFO *paths,
                               UINT32 *modes_count,DISPLAYCONFIG_MODE_INFO *modes,
                               DISPLAYCONFIG_TOPOLOGY_ID *topology)
{
    const BOOL database=!!(flags & QDC_DATABASE_CURRENT);
    if (!paths_count || !modes_count || !paths || !modes || !*paths_count || !*modes_count ||
        !valid_display_config_flags(flags) || database!=!!topology)
        return ERROR_INVALID_PARAMETER;

    const BOOL virtual_mode=!!(flags & QDC_VIRTUAL_MODE_AWARE);
    const UINT32 mode_count=virtual_mode ? 3 : 2;
    if (*modes_count<mode_count) return ERROR_INSUFFICIENT_BUFFER;

    DEVMODEW current={.dmSize=sizeof(current)};
    if (!EnumDisplaySettingsExW(NULL,ENUM_CURRENT_SETTINGS,&current,0)) return ERROR_GEN_FAILURE;

    const LUID luid={1,0};
    const UINT32 width=current.dmPelsWidth, height=current.dmPelsHeight;
    const UINT32 frequency=current.dmDisplayFrequency;
    const DISPLAYCONFIG_SCANLINE_ORDERING ordering=DISPLAYCONFIG_SCANLINE_ORDERING_PROGRESSIVE;
    DISPLAYCONFIG_PATH_INFO path={
        .sourceInfo={.adapterId=luid,.statusFlags=DISPLAYCONFIG_SOURCE_IN_USE},
        .targetInfo={
            .adapterId=luid,
            .outputTechnology=DISPLAYCONFIG_OUTPUT_TECHNOLOGY_OTHER,
            .rotation=DISPLAYCONFIG_ROTATION_IDENTITY,
            .scaling=DISPLAYCONFIG_SCALING_IDENTITY,
            .refreshRate={frequency,1},
            .scanLineOrdering=ordering,
            .targetAvailable=TRUE,
            .statusFlags=DISPLAYCONFIG_TARGET_IN_USE,
        },
        .flags=DISPLAYCONFIG_PATH_ACTIVE,
    };
    modes[0]=(DISPLAYCONFIG_MODE_INFO){
        .infoType=DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE,
        .adapterId=luid,
        .sourceMode={
            .width=width,.height=height,.pixelFormat=DISPLAYCONFIG_PIXELFORMAT_32BPP,
            .position=current.dmPosition,
        },
    };
    modes[1]=(DISPLAYCONFIG_MODE_INFO){
        .infoType=DISPLAYCONFIG_MODE_INFO_TYPE_TARGET,
        .adapterId=luid,
        .targetMode.targetVideoSignalInfo={
            .pixelRate=(UINT64)frequency*width*height,
            .hSyncFreq={frequency*width,1},
            .vSyncFreq={frequency,1},
            .activeSize={width,height},
            .totalSize={database ? 0 : width,database ? 0 : height},
            .videoStandard=255, /* D3DKMDT_VSS_OTHER */
            .scanLineOrdering=ordering,
        },
    };
    if (virtual_mode) {
        path.flags|=DISPLAYCONFIG_PATH_SUPPORT_VIRTUAL_MODE;
        path.sourceInfo.cloneGroupId=DISPLAYCONFIG_PATH_CLONE_GROUP_INVALID;
        path.sourceInfo.sourceModeInfoIdx=0;
        path.targetInfo.targetModeInfoIdx=1;
        path.targetInfo.desktopModeInfoIdx=2;
        modes[2]=(DISPLAYCONFIG_MODE_INFO){
            .infoType=DISPLAYCONFIG_MODE_INFO_TYPE_DESKTOP_IMAGE,
            .adapterId=luid,
        };
        /* MinGW's ABI-sized mode union omits the desktop image member. */
        const DISPLAYCONFIG_DESKTOP_IMAGE_INFO desktop={
            .PathSourceSize={width,height},
            .DesktopImageRegion={0,0,width,height},
            .DesktopImageClip={0,0,width,height},
        };
        _Static_assert(sizeof(desktop)<=sizeof(modes[2].targetMode),"display mode union size");
        for (UINT i=0;i<sizeof(desktop);i++)
            ((BYTE *)&modes[2].targetMode)[i]=((const BYTE *)&desktop)[i];
    } else {
        path.sourceInfo.modeInfoIdx=0;
        path.targetInfo.modeInfoIdx=1;
    }
    paths[0]=path;
    *paths_count=1;
    *modes_count=mode_count;
    if (topology) *topology=DISPLAYCONFIG_TOPOLOGY_INTERNAL;
    return ERROR_SUCCESS;
}
