struct feature_event {
    HANDLE event;
    DWORD thread;
    unsigned calls;
};

static void WINAPI feature_changed(void *context)
{
    struct feature_event *signal=context;
    signal->thread=GetCurrentThreadId();
    ++signal->calls;
    SetEvent(signal->event);
}

static void check_feature_configuration(void)
{
    HMODULE nt=LoadLibraryW(L"ntdll.dll");
    ULONGLONG (WINAPI *version)(void)=(void *)GetProcAddress(nt,"RtlQueryFeatureConfigurationChangeStamp");
    LONG (WINAPI *query)(ULONG,ULONG,ULONGLONG *,void *)=
        (void *)GetProcAddress(nt,"RtlQueryFeatureConfiguration");
    LONG (WINAPI *all)(ULONG,ULONGLONG *,void *,SIZE_T *)=
        (void *)GetProcAddress(nt,"RtlQueryAllFeatureConfigurations");
    LONG (WINAPI *watch)(void (WINAPI *)(void *),void *,const ULONGLONG *,HANDLE *)=
        (void *)GetProcAddress(nt,"RtlRegisterFeatureConfigurationChangeNotification");
    BOOLEAN (WINAPI *unwatch)(HANDLE)=(void *)GetProcAddress(nt,"RtlUnregisterFeatureConfigurationChangeNotification");
    if (!version || !query || !all || !watch || !unwatch) ExitProcess(860);
    ULONGLONG stamp=0,current=version();
    DWORD output[3]={0x123,0x234,0x345};
    if (!current || current!=*(volatile DWORD *)0x7ffe0a90 ||
        query(1,2,&stamp,output)!=(LONG)0xc000000d || stamp) ExitProcess(861);
    for (ULONG type=0;type<2;type++) {
        SIZE_T count=1;
        if (query(1,type,&stamp,output)!=(LONG)0xc0000225 || stamp!=current ||
            all(type,NULL,output,&count) || count || output[0]!=0x123 ||
            output[1]!=0x234 || output[2]!=0x345) ExitProcess(862);
    }
    struct feature_event signal={CreateEventW(NULL,TRUE,FALSE,NULL)};
    HANDLE stable=NULL,stale=NULL;
    if (!signal.event || watch(feature_changed,&signal,&current,&stable) || !stable ||
        WaitForSingleObject(signal.event,0)!=WAIT_TIMEOUT || !unwatch(stable)) ExitProcess(863);
    stamp=current-1;
    if (watch(feature_changed,&signal,&stamp,&stale) || !stale || stamp!=current-1 ||
        WaitForSingleObject(signal.event,5000)!=WAIT_OBJECT_0 || !unwatch(stale) ||
        signal.calls!=1 || signal.thread==GetCurrentThreadId() || !CloseHandle(signal.event)) ExitProcess(864);
    if (!FreeLibrary(nt)) ExitProcess(865);
}
