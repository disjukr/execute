static void check_directory_query(void)
{
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    struct string_arg { USHORT length,capacity; WCHAR *data; };
    WCHAR path[]=L"\\??\\C:\\Apps", mask[]=L"gpu-?.DAT";
    struct string_arg directory={sizeof(path)-2,sizeof(path),path}, pattern={sizeof(mask)-2,sizeof(mask),mask};
    struct { ULONG length; HANDLE root; void *name; ULONG flags; void *sd,*qos; } attr={sizeof(attr),NULL,&directory,64};
    struct { ULONG_PTR status,bytes; } io;
    LONG (WINAPI *open_dir)(HANDLE *,DWORD,void *,void *,DWORD,DWORD)=(void *)required(ntdll,"NtOpenFile");
    typedef LONG (WINAPI *query_fn)(HANDLE,HANDLE,void *,void *,void *,void *,DWORD,DWORD,BYTE,void *,BYTE);
    query_fn query=(void *)required(ntdll,"NtQueryDirectoryFile");
    query_fn next=(void *)required(ntdll,"ZwQueryDirectoryFile");
    HANDLE handle;
    DWORD data[128];
    if (open_dir(&handle,FILE_LIST_DIRECTORY|SYNCHRONIZE,&attr,&io,7,0x21) ||
        query(handle,NULL,NULL,NULL,&io,data,sizeof(data),12,TRUE,&pattern,TRUE) ||
        io.bytes!=30 || data[0] || data[2]!=18 || ((WCHAR *)(data+3))[4]!='A') ExitProcess(603);
    if (next(handle,NULL,NULL,NULL,&io,data,sizeof(data),12,TRUE,NULL,FALSE) ||
        ((WCHAR *)(data+3))[4]!='B' ||
        next(handle,NULL,NULL,NULL,&io,data,sizeof(data),12,TRUE,NULL,FALSE)!=(LONG)0x80000006 ||
        io.status!=0x80000006 || io.bytes) ExitProcess(604);
    if (query(handle,NULL,NULL,NULL,&io,data,sizeof(data),3,FALSE,NULL,TRUE) ||
        data[0]!=112 || data[15]!=18 || data[10]!=3 || data[28] || data[38]!=4 ||
        io.bytes!=224) ExitProcess(605);
    if (query(handle,NULL,NULL,NULL,&io,data,16,12,TRUE,NULL,TRUE)!=(LONG)0x80000005 ||
        io.bytes!=16 || data[2]!=18 ||
        next(handle,NULL,NULL,NULL,&io,data,sizeof(data),12,TRUE,NULL,FALSE) ||
        ((WCHAR *)(data+3))[4]!='A' || !CloseHandle(handle) ||
        next(handle,NULL,NULL,NULL,&io,data,sizeof(data),12,TRUE,NULL,FALSE)!=(LONG)0xc0000008)
        ExitProcess(606);
}
