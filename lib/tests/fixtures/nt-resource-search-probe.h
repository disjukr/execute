static void check_nt_path_buffer(HMODULE ntdll)
{
    struct buffer { BYTE *data,*initial; SIZE_T size,capacity,reserved[2]; };
    struct path { USHORT length,capacity; WCHAR *text; struct buffer storage; WCHAR nul; };
    NTSTATUS (NTAPI *convert)(ULONG,struct path *,ULONG *,WCHAR **) =
        (void *)GetProcAddress(ntdll,"RtlNtPathNameToDosPathName");
    NTSTATUS (NTAPI *grow)(ULONG,struct buffer *,SIZE_T) =
        (void *)GetProcAddress(ntdll,"RtlpEnsureBufferSize");
    BYTE data[16]={11,22,33,44};
    struct buffer buffer={data,data,4,sizeof(data)};
    if (!grow || !convert || grow(0,&buffer,10) || buffer.data!=data || buffer.size!=10 ||
        grow(0,&buffer,30) || buffer.data==data || buffer.initial!=data || buffer.size!=30 ||
        buffer.capacity!=16 || buffer.data[3]!=44 || grow(2,&buffer,31)!=(LONG)0xc000000d ||
        buffer.size!=30 || !HeapFree(GetProcessHeap(),0,buffer.data)) ExitProcess(607);
    WCHAR text[48]=L"\\??\\unc\\srv\\foo";
    struct path path={30,sizeof(text),text,{(BYTE *)text,(BYTE *)text,sizeof(text),sizeof(text)}};
    WCHAR *part=text+12;
    ULONG kind=9;
    if (convert(1,&path,&kind,&part)!=(LONG)0xc000000d || kind || part!=text+12 ||
        convert(0,&path,&kind,&part) || kind!=2 || part!=text+6 || path.length!=18 ||
        path.capacity!=sizeof(text) || path.text!=text || text[0]!='\\' || text[1]!='\\' ||
        text[2]!='s' || *part!='f' || text[9] || convert(0,&path,&kind,NULL) || kind!=4) ExitProcess(608);
    WCHAR drive[]=L"\\??\\C:\\foo";
    path=(struct path){sizeof(drive)-2,sizeof(drive),drive,{(BYTE *)drive,(BYTE *)drive,sizeof(drive),sizeof(drive)}};
    if (convert(0,&path,&kind,NULL) || kind!=3 || path.length!=12 || drive[0]!='C' || drive[6])
        ExitProcess(609);
}

static void check_nt_resource_search(void)
{
    HMODULE ntdll=LoadLibraryW(L"ntdll.dll");
    check_nt_path_buffer(ntdll);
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
