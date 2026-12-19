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

static void check_image_handle_path(HANDLE file,DWORD flags,const WCHAR *expected)
{
    static WCHAR wide[512];
    static char ansi[2048],bytes[2048];
    DWORD n=0;
    while (expected[n]) n++;
    wide[0]='!'; wide[n+1]='?';
    if (GetFinalPathNameByHandleW(file,NULL,0,flags)!=n+1 ||
        GetFinalPathNameByHandleW(file,wide,n,flags)!=n+1 || wide[0]!='!' ||
        GetFinalPathNameByHandleW(file,wide,n+1,flags)!=n || wide[n+1]!='?') ExitProcess(720+flags);
    for (DWORD i=0;i<=n;i++) if (wide[i]!=expected[i]) ExitProcess(730+flags);
    DWORD count=WideCharToMultiByte(CP_ACP,0,expected,-1,bytes,sizeof(bytes),NULL,NULL);
    if (!count || count>=sizeof(ansi)) ExitProcess(740);
    ansi[0]='!'; ansi[count]='?';
    if (GetFinalPathNameByHandleA(file,NULL,0,flags)!=count ||
        GetFinalPathNameByHandleA(file,ansi,count-1,flags)!=count || ansi[0]!='!' ||
        GetFinalPathNameByHandleA(file,ansi,count,flags)!=count-1 || ansi[count]!='?') ExitProcess(741+flags);
    for (DWORD i=0;i<count;i++) if (ansi[i]!=bytes[i]) ExitProcess(752+flags);
}

static void check_image_handle(const WCHAR *dos,const WCHAR *native)
{
    WCHAR root[4];
    static WCHAR guid[512],extended[512]=L"\\\\?\\";
    HANDLE file=CreateFileW(dos,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                            NULL,OPEN_EXISTING,0,NULL);
    if (file==INVALID_HANDLE_VALUE || !GetVolumePathNameW(dos,root,4) ||
        !GetVolumeNameForVolumeMountPointW(root,guid,50)) ExitProcess(764);
    for (DWORD i=0;;i++) if (!(extended[4+i]=dos[i])) break;
    for (DWORD i=0;;i++) if (!(guid[49+i]=dos[3+i])) break;
    check_image_handle_path(file,VOLUME_NAME_DOS,extended);
    check_image_handle_path(file,VOLUME_NAME_GUID,guid);
    check_image_handle_path(file,VOLUME_NAME_NT,native);
    check_image_handle_path(file,VOLUME_NAME_NONE,dos+2);
    check_image_handle_path(file,VOLUME_NAME_GUID|FILE_NAME_OPENED,guid);
    if (GetFinalPathNameByHandleW(file,NULL,0,VOLUME_NAME_NT|VOLUME_NAME_GUID) ||
        GetLastError()!=ERROR_INVALID_PARAMETER || !CloseHandle(file) ||
        GetFinalPathNameByHandleW(file,NULL,0,VOLUME_NAME_NT) ||
        GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(765);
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
    check_image_handle(dos,native);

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
