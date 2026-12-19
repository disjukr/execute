static void check_ansi_image_name(HANDLE process,DWORD flags,const WCHAR *path)
{
    static char output[2048],expected[2048];
    int bytes=WideCharToMultiByte(CP_ACP,0,path,-1,expected,sizeof(expected),NULL,NULL);
    if (bytes<2 || bytes>=sizeof(output)) ExitProcess(682);
    DWORD size=bytes-1;
    output[0]='!';
    if (QueryFullProcessImageNameA(process,flags,output,&size) ||
        GetLastError()!=ERROR_INSUFFICIENT_BUFFER || size!=bytes-1 || output[0]!='!') ExitProcess(683);
    size=bytes;
    output[bytes]='!';
    SetLastError(5555);
    if (!QueryFullProcessImageNameA(process,flags,output,&size) || GetLastError()!=5555 ||
        size!=bytes-1 || output[bytes]!='!') ExitProcess(684);
    for (int i=0;i<bytes;i++) if (output[i]!=expected[i]) ExitProcess(685);
}

/* Windows returns a counted, terminated string immediately after the
 * ABI-sized UNICODE_STRING, including for a WoW64 caller. */
static void check_process_names(void)
{
    struct string { USHORT length,maximum; WCHAR *buffer; };
    struct { struct string name; WCHAR room[512]; } out;
    HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *query)(HANDLE,ULONG,void *,ULONG,ULONG *)=(void *)GetProcAddress(nt,"NtQueryInformationProcess");
    HANDLE self=GetCurrentProcess();
    WCHAR dos[MAX_PATH],native[512],drive[3],device[64];
    DWORD len=GetModuleFileNameW(NULL,dos,MAX_PATH);
    if (!query || len<3 || len>=MAX_PATH || dos[1]!=':') ExitProcess(189);
    drive[0]=dos[0]; drive[1]=':'; drive[2]=0;
    if (!QueryDosDeviceW(drive,device,64)) ExitProcess(190);
    DWORD count=512,prefix=0;
    native[0]='!';
    if (QueryFullProcessImageNameW(self,2,native,&count) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        native[0]!='!' || count!=512) ExitProcess(207);
    SetLastError(5555);
    if (!QueryFullProcessImageNameW(self,PROCESS_NAME_NATIVE,native,&count) ||
        GetLastError()!=5555) ExitProcess(191);
    DWORD short_count=count;
    out.room[0]='!';
    if (QueryFullProcessImageNameW(self,PROCESS_NAME_NATIVE,out.room,&short_count) ||
        GetLastError()!=ERROR_INSUFFICIENT_BUFFER || short_count!=count || out.room[0]!='!') ExitProcess(208);
    while (device[prefix]) {
        if (device[prefix]!=native[prefix]) ExitProcess(192);
        prefix++;
    }
    if (prefix<8 || prefix+len-2!=count) ExitProcess(193);
    for (DWORD i=2;i<=len;i++)
        if (native[prefix+i-2]!=dos[i]) ExitProcess(194);
    check_ansi_image_name(self,0,dos);
    check_ansi_image_name(self,PROCESS_NAME_NATIVE,native);

    const ULONG classes[]={27,43,60};
    const WCHAR *expected[]={native,dos,GetCommandLineW()};
    for (ULONG k=0;k<3;k++) {
        ULONG needed=0,ret=0,chars=0;
        while (expected[k][chars]) chars++;
        if (query(self,classes[k],NULL,0,&needed)!=(LONG)0xc0000004 ||
            needed!=sizeof(out.name)+(chars+1)*sizeof(WCHAR) || needed>sizeof(out)-2) ExitProcess(195+k);
        out.name.length=0xabcd;
        if (query(self,classes[k],&out,needed-1,&ret)!=(LONG)0xc0000004 ||
            ret!=needed || out.name.length!=0xabcd) ExitProcess(198+k);
        out.room[chars+1]=0x1234;
        if (query(self,classes[k],&out,needed,&ret) || ret!=needed ||
            out.name.buffer!=out.room || out.name.length!=chars*2 || out.name.maximum!=chars*2+2 ||
            out.room[chars+1]!=0x1234) ExitProcess(201+k);
        for (ULONG i=0;i<=chars;i++)
            if (expected[k][i]!=out.room[i]) ExitProcess(204+k);
    }
}
