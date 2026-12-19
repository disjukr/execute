#include <windows.h>
#include <cfgmgr32.h>
#include "working-set.h"

static DWORD CALLBACK unexpected_device_event(HCMNOTIFICATION notification, void *context, CM_NOTIFY_ACTION action,
                                              CM_NOTIFY_EVENT_DATA *data, DWORD size)
{
    ExitProcess(8);
}

static void check_local_profile(void)
{
    HMODULE userenv=LoadLibraryW(L"userenv.dll");
    BOOL (WINAPI *profile_type)(DWORD *)=userenv ? (void *)GetProcAddress(userenv,"GetProfileType") : NULL;
    DWORD flags=~0u;
    if (!profile_type || !profile_type(&flags) || flags || !FreeLibrary(userenv)) ExitProcess(7);
}

static void check_device_registration(void)
{
    typedef CONFIGRET (WINAPI *register_fn)(CM_NOTIFY_FILTER *,void *,PCM_NOTIFY_CALLBACK,HCMNOTIFICATION *);
    typedef CONFIGRET (WINAPI *unregister_fn)(HCMNOTIFICATION);
    typedef CONFIGRET (WINAPI *list_size_fn)(ULONG *,GUID *,DEVINSTID_W,ULONG);
    typedef CONFIGRET (WINAPI *list_fn)(GUID *,DEVINSTID_W,WCHAR *,ULONG,ULONG);
    HMODULE cfg=LoadLibraryW(L"cfgmgr32.dll");
    if (!cfg) ExitProcess(9);
    register_fn register_notification=(register_fn)GetProcAddress(cfg,"CM_Register_Notification");
    unregister_fn unregister_notification=(unregister_fn)GetProcAddress(cfg,"CM_Unregister_Notification");
    list_size_fn list_size=(list_size_fn)GetProcAddress(cfg,"CM_Get_Device_Interface_List_SizeW");
    list_fn list=(list_fn)GetProcAddress(cfg,"CM_Get_Device_Interface_ListW");
    if (!register_notification || !unregister_notification || !list_size || !list) ExitProcess(10);
    __typeof__(&CM_Get_Device_ID_List_SizeW) id_size=(void *)GetProcAddress(cfg,"CM_Get_Device_ID_List_SizeW");
    __typeof__(&CM_Get_Device_ID_ListW) ids=(void *)GetProcAddress(cfg,"CM_Get_Device_ID_ListW");
    __typeof__(&CM_Get_Device_ID_List_Size_ExW) extended_size=(void *)GetProcAddress(cfg,"CM_Get_Device_ID_List_Size_ExW");
    __typeof__(&CM_Get_Device_ID_List_ExW) extended_ids=(void *)GetProcAddress(cfg,"CM_Get_Device_ID_List_ExW");
    WCHAR devices[2]={'?','!'};
    ULONG count=123;
    const ULONG present=CM_GETIDLIST_FILTER_PRESENT|CM_GETIDLIST_FILTER_CLASS;
    const WCHAR display[]=L"{4d36e968-e325-11ce-bfc1-08002be10318}";
    if (!id_size || !ids || !extended_size || !extended_ids ||
        id_size(&count,NULL,0) || count!=1 || ids(NULL,devices,count,0) || devices[0] || devices[1]!='!' ||
        id_size(&count,NULL,present)!=CR_INVALID_POINTER || count ||
        id_size(&count,L"bad",present)!=CR_INVALID_DATA || count ||
        id_size(&count,display,present) || count!=1 || ids(display,devices,0,present)!=CR_INVALID_POINTER ||
        extended_size(&count,L"PCI",CM_GETIDLIST_FILTER_ENUMERATOR,NULL) || count!=1 ||
        extended_ids(display,devices,count,present,NULL) || devices[0] || devices[1]!='!' ||
        extended_ids(NULL,devices,1,0,(HMACHINE)1)!=CR_MACHINE_UNAVAILABLE ||
        id_size(&count,NULL,0x80000000)!=CR_INVALID_FLAG) ExitProcess(17);

    static CM_NOTIFY_FILTER filter={.cbSize=sizeof(filter),.FilterType=CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE,
        .u.DeviceInterface.ClassGuid={0x1024e4c9,0x47c9,0x48d3,{0xb4,0xa8,0xf9,0xdf,0x78,0x52,0x3b,0x53}}};
    HCMNOTIFICATION first=NULL,second=NULL;
    if (register_notification(&filter,NULL,unexpected_device_event,&first) || !first) ExitProcess(11);
    filter.Flags=CM_NOTIFY_FILTER_FLAG_ALL_INTERFACE_CLASSES;
    if (register_notification(&filter,NULL,unexpected_device_event,&second)!=CR_INVALID_DATA || second)
        ExitProcess(12);
    filter.Flags=0;
    if (register_notification(&filter,NULL,unexpected_device_event,&second) || !second || first==second ||
        unregister_notification(first) || unregister_notification(first)!=CR_FAILURE ||
        unregister_notification(second)) ExitProcess(13);
    ULONG length=0;
    WCHAR links[1]={L'?'};
    GUID *class=&filter.u.DeviceInterface.ClassGuid;
    if (list_size(&length,class,NULL,0) || length!=1 ||
        list(class,NULL,links,0,0)!=CR_BUFFER_SMALL || list(class,NULL,links,length,0) || links[0])
        ExitProcess(14);
    CONFIGRET (WINAPI *size_ex)(ULONG *,GUID *,DEVINSTID_W,ULONG,HMACHINE)=
        (void *)GetProcAddress(cfg,"CM_Get_Device_Interface_List_Size_ExW");
    CONFIGRET (WINAPI *list_ex)(GUID *,DEVINSTID_W,WCHAR *,ULONG,ULONG,HMACHINE)=
        (void *)GetProcAddress(cfg,"CM_Get_Device_Interface_List_ExW");
    length=0;
    links[0]='?';
    if (!size_ex || !list_ex || size_ex(&length,class,NULL,0,NULL) || length!=1 ||
        list_ex(class,NULL,links,0,0,NULL)!=CR_BUFFER_SMALL ||
        list_ex(class,NULL,links,length,0,NULL) || links[0] ||
        size_ex(&length,class,NULL,0,(HMACHINE)1)!=CR_MACHINE_UNAVAILABLE) ExitProcess(16);
    if (register_notification(&filter,NULL,unexpected_device_event,&first) || !FreeLibrary(cfg))
        ExitProcess(15);
}

void start(void)
{
    check_working_set();
    HANDLE mutex=CreateMutexW(NULL,TRUE,L"Execute XAML startup fixture");
    if (!mutex || GetLastError()==ERROR_ALREADY_EXISTS) ExitProcess(1);
    HANDLE duplicate=CreateMutexW(NULL,TRUE,L"Execute XAML startup fixture");
    if (!duplicate || GetLastError()!=ERROR_ALREADY_EXISTS || !ReleaseMutex(duplicate) ||
        ReleaseMutex(mutex) || GetLastError()!=ERROR_NOT_OWNER ||
        !CloseHandle(duplicate) || !CloseHandle(mutex)) ExitProcess(2);

    SYSTEM_INFO info;
    DWORD_PTR process_mask=0,system_mask=0;
    GetSystemInfo(&info);
    HANDLE query=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,GetCurrentProcessId());
    if (!query || !GetProcessAffinityMask(query,&process_mask,&system_mask) ||
        !process_mask || process_mask!=info.dwActiveProcessorMask ||
        system_mask!=info.dwActiveProcessorMask || !CloseHandle(query)) ExitProcess(3);
    HANDLE restricted=OpenProcess(SYNCHRONIZE,FALSE,GetCurrentProcessId());
    if (!restricted || GetProcessAffinityMask(restricted,&process_mask,&system_mask) ||
        GetLastError()!=ERROR_ACCESS_DENIED || !CloseHandle(restricted)) ExitProcess(4);

    WCHAR output[MAX_PATH],*part;
    DWORD need=SearchPathW(L"C:\\absent;C:\\other",L"startup",L".bin",0,NULL,NULL);
    if (!need || need>MAX_PATH ||
        SearchPathW(L"C:\\absent;C:\\other",L"startup",L".bin",MAX_PATH,output,&part)!=need-1 ||
        lstrcmpiW(output,L"C:\\other\\startup.bin") ||
        CompareStringOrdinal(part,-1,L"startup.bin",-1,FALSE)!=CSTR_EQUAL) ExitProcess(5);
    if (!SetEnvironmentVariableW(L"PATH",L"C:\\absent;C:\\other") ||
        !SearchPathW(NULL,L"startup",L".bin",MAX_PATH,output,&part) ||
        lstrcmpiW(output,L"C:\\other\\startup.bin") ||
        CompareStringOrdinal(part,-1,L"startup.bin",-1,FALSE)!=CSTR_EQUAL ||
        !SearchPathW(L"C:\\absent",L"C:\\other\\startup",L".bin",MAX_PATH,output,&part) ||
        lstrcmpiW(output,L"C:\\other\\startup.bin")) ExitProcess(6);
    if (SearchPathW(NULL,L"absent",L".bin",MAX_PATH,output,&part) ||
        GetLastError()!=ERROR_FILE_NOT_FOUND ||
        SearchPathW(NULL,L"   ",NULL,MAX_PATH,output,&part) ||
        GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(7);
    check_local_profile();
    check_device_registration();
    ExitProcess(42);
}
