static void check_alpc_port(void)
{
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *create)(HANDLE *,void *,void *)=(void *)GetProcAddress(ntdll,"NtAlpcCreatePort");
    LONG (WINAPI *disconnect)(HANDLE,ULONG)=(void *)GetProcAddress(ntdll,"NtAlpcDisconnectPort");
    LONG (WINAPI *query)(HANDLE,ULONG,void *,ULONG,ULONG *)=(void *)GetProcAddress(ntdll,"NtAlpcQueryInformation");
    static const WCHAR port_name[]=L"\\RPC Control\\ExecuteGuestAlpcProbe";
    struct { USHORT length,capacity; const WCHAR *text; } name={sizeof(port_name)-2,sizeof(port_name),port_name};
    struct { ULONG size; HANDLE root; const void *name; ULONG flags; void *security,*qos; } attrs={
        sizeof(attrs),NULL,&name,0x40,NULL,NULL
    };
    HANDLE listener=NULL,unused=NULL;
    struct { ULONG flags,sequence; ULONG_PTR context; } info={0};
    ULONG used=0;
    if (!create || !disconnect || !query || create(&listener,&attrs,NULL) || !listener ||
        create(&unused,&attrs,NULL)!=(LONG)0xc0000035 || unused || query(listener,0,&info,sizeof(info),&used) ||
        used!=sizeof(info) || info.flags!=0x20000 || info.sequence || info.context)
        ExitProcess(167);
    if (disconnect(listener,2)!=(LONG)0xc000000d || disconnect(listener,0) ||
        disconnect(listener,1)!=(LONG)0xc0000037 || create(&unused,&attrs,NULL)!=(LONG)0xc0000035 ||
        !CloseHandle(listener) || create(&listener,&attrs,NULL) || !CloseHandle(listener)) ExitProcess(168);
}
