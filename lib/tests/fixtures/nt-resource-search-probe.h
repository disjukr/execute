static void check_nt_resource_search(void)
{
    HMODULE ntdll=LoadLibraryW(L"ntdll.dll");
    NTSTATUS (NTAPI *search)(HMODULE,const ULONG_PTR *,ULONG,ULONG,void **,SIZE_T *,WCHAR *,ULONG *)=
        (void *)GetProcAddress(ntdll,"LdrResSearchResource");
    NTSTATUS (NTAPI *full_path)(const WCHAR *,ULONG,WCHAR *,WCHAR **,ULONG *)=
        (void *)GetProcAddress(ntdll,"RtlGetFullPathName_UEx");
    if (!search || !full_path) ExitProcess(551);

    WCHAR path[32],*part=(WCHAR *)1;
    ULONG count=~0u;
    SetLastError(155);
    if (full_path(L"C:\\Example\\File.txt",sizeof(path),path,&part,&count) ||
        count!=38 || part!=path+11 || *part!=L'F' || GetLastError()!=155)
        ExitProcess(552);
    if (full_path(L"C:\\Example\\File.txt",0,NULL,&part,&count) || count!=40 || part ||
        full_path(L"",0,NULL,&part,&count)!=(NTSTATUS)0xc0000033 || count || part)
        ExitProcess(553);

    HMODULE image=GetModuleHandleW(NULL);
    const ULONG_PTR id[]={10,201,0},absent[]={10,999,0};
    HRSRC resource=FindResourceExW(image,MAKEINTRESOURCEW(10),MAKEINTRESOURCEW(201),0);
    HGLOBAL reference=LoadResource(image,resource);
    void *address=NULL;
    SIZE_T size=0;
    if (!resource || !reference || search(image,id,3,0,&address,&size,NULL,NULL) ||
        address!=LockResource(reference) || size!=SizeofResource(image,resource) || !size)
        ExitProcess(554);
    if (search(image,absent,3,0,NULL,NULL,NULL,NULL)!=(NTSTATUS)0xc000008b ||
        search(image,id,2,0,NULL,NULL,NULL,NULL)!=(NTSTATUS)0xc00000f1)
        ExitProcess(555);
}
