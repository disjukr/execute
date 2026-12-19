static void check_proc_thread_attributes(void)
{
    HMODULE k32=GetModuleHandleW(L"kernel32.dll");
    BOOL (WINAPI *init)(LPPROC_THREAD_ATTRIBUTE_LIST,DWORD,DWORD,SIZE_T *)=
        (void *)GetProcAddress(k32,"InitializeProcThreadAttributeList");
    BOOL (WINAPI *update)(LPPROC_THREAD_ATTRIBUTE_LIST,DWORD,DWORD_PTR,void *,SIZE_T,void *,SIZE_T *)=
        (void *)GetProcAddress(k32,"UpdateProcThreadAttribute");
    void (WINAPI *drop)(LPPROC_THREAD_ATTRIBUTE_LIST)=
        (void *)GetProcAddress(k32,"DeleteProcThreadAttributeList");
    if (!init || !update || !drop) ExitProcess(541);

    ULONG_PTR storage[32];
    LPPROC_THREAD_ATTRIBUTE_LIST list=(void *)storage;
    SIZE_T bytes=0;
    if (init(NULL,4,0,&bytes) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER ||
        !bytes || bytes>sizeof(storage)) ExitProcess(542);
    SIZE_T short_size=bytes-1;
    if (init(list,4,0,&short_size) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER ||
        short_size!=bytes || !init(list,4,0,&bytes)) ExitProcess(543);

    struct {
        PSID sid;
        PSID_AND_ATTRIBUTES capabilities;
        DWORD count,reserved;
    } capabilities={0};
    DWORD policy=1;
    ULONGLONG mitigations[2]={0};
    if (update(list,0,0x20009,&capabilities,sizeof(capabilities)-1,NULL,NULL) ||
        GetLastError()!=ERROR_BAD_LENGTH ||
        !update(list,0,0x20009,&capabilities,sizeof(capabilities),NULL,NULL)) ExitProcess(544);
    if (update(list,0,0x20009,&capabilities,sizeof(capabilities),NULL,NULL) ||
        GetLastError()!=ERROR_OBJECT_NAME_EXISTS) ExitProcess(545);
    if (!update(list,0,0x2000e,&policy,sizeof(policy),NULL,NULL) ||
        !update(list,0,0x2000f,&policy,sizeof(policy),NULL,NULL) ||
        !update(list,0,PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY,mitigations,sizeof(mitigations),NULL,NULL))
        ExitProcess(546);
    if (update(list,0,PROC_THREAD_ATTRIBUTE_PARENT_PROCESS,&policy,sizeof(policy),NULL,NULL) ||
        GetLastError()!=ERROR_GEN_FAILURE) ExitProcess(547);

    STARTUPINFOEXW startup={{sizeof(startup)},list};
    PROCESS_INFORMATION child;
    if (CreateProcessW(L"C:\\unsupported.exe",NULL,NULL,NULL,FALSE,EXTENDED_STARTUPINFO_PRESENT,
                       NULL,NULL,&startup.StartupInfo,&child) || GetLastError()!=ERROR_NOT_SUPPORTED)
        ExitProcess(548);
    drop(list);

    if (!init(list,4,0,&bytes) ||
        !update(list,0,0x2000e,&policy,sizeof(policy),NULL,NULL)) ExitProcess(549);
    drop(list);

    /* CET user shadow stacks are absent on the guest CPU. Explicit OFF
     * can proceed to image lookup. ON, STRICT and other bits cannot. */
    for (unsigned mode=1;mode<=4;mode++) {
        mitigations[1]=(ULONGLONG)mode<<28;
        if (!init(list,4,0,&bytes) ||
            !update(list,0,PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY,mitigations,sizeof(mitigations),NULL,NULL))
            ExitProcess(550);
        if (CreateProcessW(L"C:\\missing.exe",NULL,NULL,NULL,FALSE,EXTENDED_STARTUPINFO_PRESENT,
                           NULL,NULL,&startup.StartupInfo,&child) ||
            GetLastError()!=(mode==2 ? ERROR_FILE_NOT_FOUND : ERROR_NOT_SUPPORTED)) ExitProcess(551+mode);
        drop(list);
    }
}
