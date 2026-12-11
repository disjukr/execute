#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static int check_display_paths(void)
{
    UINT32 paths_count=0, modes_count=0;
    DISPLAYCONFIG_PATH_INFO path;
    DISPLAYCONFIG_MODE_INFO modes[3];
    DEVMODEW current;
    current.dmSize=sizeof(current);
    if (!EnumDisplaySettingsW(NULL,ENUM_CURRENT_SETTINGS,&current)) return 1;
    if (GetDisplayConfigBufferSizes(0,&paths_count,&modes_count)!=ERROR_INVALID_PARAMETER ||
        GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,NULL,&modes_count)!=ERROR_INVALID_PARAMETER)
        return 2;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&paths_count,&modes_count) ||
        paths_count!=1 || modes_count!=2) return 3;
    modes_count=1;
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&paths_count,&path,&modes_count,modes,NULL)!=
        ERROR_INSUFFICIENT_BUFFER) return 4;
    modes_count=2;
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&paths_count,&path,&modes_count,modes,NULL) ||
        paths_count!=1 || modes_count!=2 || path.flags!=DISPLAYCONFIG_PATH_ACTIVE ||
        !path.targetInfo.targetAvailable || path.sourceInfo.modeInfoIdx!=0 ||
        path.targetInfo.modeInfoIdx!=1 || modes[0].infoType!=DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE ||
        modes[1].infoType!=DISPLAYCONFIG_MODE_INFO_TYPE_TARGET ||
        modes[0].sourceMode.width!=current.dmPelsWidth || modes[0].sourceMode.height!=current.dmPelsHeight ||
        modes[1].targetMode.targetVideoSignalInfo.activeSize.cx!=current.dmPelsWidth) return 5;
    DISPLAYCONFIG_SOURCE_DEVICE_NAME source;
    source.header=(DISPLAYCONFIG_DEVICE_INFO_HEADER){
        DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,sizeof(source),path.sourceInfo.adapterId,path.sourceInfo.id,
    };
    if (DisplayConfigGetDeviceInfo(&source.header) || source.viewGdiDeviceName[0]!=L'\\') return 6;
    const UINT32 virtual_flags=QDC_ONLY_ACTIVE_PATHS|QDC_VIRTUAL_MODE_AWARE;
    if (GetDisplayConfigBufferSizes(virtual_flags,&paths_count,&modes_count) || modes_count!=3 ||
        QueryDisplayConfig(virtual_flags,&paths_count,&path,&modes_count,modes,NULL) ||
        !(path.flags&DISPLAYCONFIG_PATH_SUPPORT_VIRTUAL_MODE) ||
        path.sourceInfo.cloneGroupId!=DISPLAYCONFIG_PATH_CLONE_GROUP_INVALID ||
        path.targetInfo.targetModeInfoIdx!=1 || path.targetInfo.desktopModeInfoIdx!=2 ||
        modes[2].infoType!=DISPLAYCONFIG_MODE_INFO_TYPE_DESKTOP_IMAGE) return 7;
    DISPLAYCONFIG_TOPOLOGY_ID topology;
    if (QueryDisplayConfig(QDC_DATABASE_CURRENT,&paths_count,&path,&modes_count,modes,NULL)!=ERROR_INVALID_PARAMETER ||
        QueryDisplayConfig(QDC_DATABASE_CURRENT,&paths_count,&path,&modes_count,modes,&topology) ||
        topology!=DISPLAYCONFIG_TOPOLOGY_INTERNAL) return 8;
    return 0;
}
