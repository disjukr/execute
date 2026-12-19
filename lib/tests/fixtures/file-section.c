#include <windows.h>
#include <winternl.h>
#include "dxgi-rtl-probe.h"

static BYTE pattern(SIZE_T index)
{
    return (BYTE)(index*7+3);
}

static void check_positioned_read(HANDLE file,DWORD size)
{
    BYTE data[8];
    DWORD count;
    LARGE_INTEGER zero={0},position;
    OVERLAPPED io={.Offset=65534,.hEvent=CreateEventW(NULL,FALSE,FALSE,NULL)};
    if (!io.hEvent || !ReadFile(file,data,sizeof(data),&count,&io) || count!=8 ||
        io.Internal || io.InternalHigh!=count || WaitForSingleObject(io.hEvent,0)!=WAIT_OBJECT_0 ||
        data[0]!=pattern(65534) || data[7]!=pattern(65541)) ExitProcess(14);
    if (!ReadFile(file,data,1,&count,NULL) || count!=1 || data[0]!=pattern(65542)) ExitProcess(15);
    io.Offset=size+5;
    if (ReadFile(file,data,sizeof(data),&count,&io) || GetLastError()!=ERROR_HANDLE_EOF || count ||
        (DWORD)io.Internal!=0xc0000011 || io.InternalHigh || WaitForSingleObject(io.hEvent,0)!=WAIT_OBJECT_0 ||
        !SetFilePointerEx(file,zero,&position,FILE_CURRENT) || position.QuadPart!=65543) ExitProcess(16);
    io.Offset=size-1;
    if (!ReadFile(file,data,sizeof(data),&count,&io) || count!=1 || data[0]!=pattern(size-1) ||
        !SetFilePointerEx(file,zero,&position,FILE_CURRENT) || position.QuadPart!=size ||
        !CloseHandle(io.hEvent)) ExitProcess(17);
}

static void check_file_name(HANDLE file)
{
    static const WCHAR expected[]=L"\\Programs\\Family\\section-source.bin";
    struct { DWORD length; WCHAR name[128]; } data;
    data.name[2]=0x4321;
    if (GetFileInformationByHandleEx(file,FileNameInfo,&data,8) || GetLastError()!=ERROR_MORE_DATA ||
        data.length!=sizeof(expected)-2 || data.name[0]!='\\' || data.name[1]!='P' || data.name[2]!=0x4321)
        ExitProcess(18);
    if (!GetFileInformationByHandleEx(file,FileNameInfo,&data,sizeof(data)) || data.length!=sizeof(expected)-2)
        ExitProcess(19);
    for (unsigned i=0;i<data.length/2;i++) if (data.name[i]!=expected[i]) ExitProcess(20);
}

static void check_section_info(HANDLE section,DWORD size)
{
    typedef NTSTATUS (NTAPI *query_fn)(HANDLE,ULONG,PVOID,SIZE_T,SIZE_T *);
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    query_fn query=(query_fn)GetProcAddress(ntdll,"NtQuerySection");
    struct { void *base; DWORD attributes; LARGE_INTEGER size; } info;
    SIZE_T bytes=0;
    if (!query || query!=(query_fn)GetProcAddress(ntdll,"ZwQuerySection") ||
        query(section,0,&info,sizeof(info)-1,&bytes)!=(NTSTATUS)0xc0000004 ||
        query(section,0,&info,sizeof(info),&bytes) || bytes!=sizeof(info) ||
        info.base || info.attributes!=SEC_FILE || info.size.QuadPart!=((size+4095)&~4095u))
        ExitProcess(21);
    HANDLE self=GetCurrentProcess(),limited,extra;
    typedef NTSTATUS (NTAPI *query_object_fn)(HANDLE,ULONG,void *,ULONG,ULONG *);
    query_object_fn object=(query_object_fn)GetProcAddress(ntdll,"NtQueryObject");
    struct { UNICODE_STRING type; BYTE rest[152]; } type_info;
    ULONG returned=0;
    if (!object || object(section,2,&type_info,sizeof(type_info),&returned) || returned!=120 ||
        type_info.type.Length!=14 || type_info.type.MaximumLength!=16 ||
        (BYTE *)type_info.type.Buffer!=(BYTE *)&type_info+104) ExitProcess(24);
    for (unsigned i=0;i<8;i++) if (type_info.type.Buffer[i]!=L"Section"[i]) ExitProcess(25);
    DWORD flags=0;
    if (!GetHandleInformation(section,&flags) || flags ||
        !SetHandleInformation(section,HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT) ||
        !GetHandleInformation(section,&flags) || flags!=HANDLE_FLAG_INHERIT ||
        !SetHandleInformation(section,HANDLE_FLAG_INHERIT,0)) ExitProcess(23);
    if (!DuplicateHandle(self,section,self,&limited,SECTION_MAP_READ,FALSE,0) ||
        query(limited,0,&info,sizeof(info),NULL)!=(NTSTATUS)0xc0000022 ||
        DuplicateHandle(self,limited,self,&extra,SECTION_QUERY,FALSE,0) || GetLastError()!=ERROR_ACCESS_DENIED ||
        !SetHandleInformation(limited,HANDLE_FLAG_PROTECT_FROM_CLOSE,HANDLE_FLAG_PROTECT_FROM_CLOSE) ||
        CloseHandle(limited) || !SetHandleInformation(limited,HANDLE_FLAG_PROTECT_FROM_CLOSE,0) ||
        !CloseHandle(limited) || query(limited,0,&info,sizeof(info),NULL)!=(NTSTATUS)0xc0000008)
        ExitProcess(22);
}

static void check_native_file_open(void)
{
    typedef NTSTATUS (NTAPI *open_fn)(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES,PIO_STATUS_BLOCK,
                                     PLARGE_INTEGER,ULONG,ULONG,ULONG,ULONG,PVOID,ULONG);
    typedef NTSTATUS (NTAPI *reopen_fn)(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES,PIO_STATUS_BLOCK,ULONG,ULONG);
    typedef NTSTATUS (NTAPI *close_fn)(HANDLE);
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    open_fn open=(open_fn)GetProcAddress(ntdll,"NtCreateFile");
    open_fn zw_open=(open_fn)GetProcAddress(ntdll,"ZwCreateFile");
    close_fn close=(close_fn)GetProcAddress(ntdll,"NtClose");
    reopen_fn reopen=(reopen_fn)GetProcAddress(ntdll,"NtOpenFile");
    reopen_fn zw_reopen=(reopen_fn)GetProcAddress(ntdll,"ZwOpenFile");
    if (!open || !close || !zw_open || !reopen || !zw_reopen) ExitProcess(8);

    WCHAR path[]=L"\\??\\D:\\Programs\\Family\\section-source.binX";
    UNICODE_STRING name={sizeof(path)-2*sizeof(WCHAR),sizeof(path),path};
    OBJECT_ATTRIBUTES attrs={.Length=sizeof(attrs),.ObjectName=&name,.Attributes=0x40};
    IO_STATUS_BLOCK io;
    HANDLE handle=NULL;
    if (open(&handle,GENERIC_READ,&attrs,&io,NULL,0,FILE_SHARE_READ,1,0x40,NULL,0) ||
        !handle || io.Status || io.Information!=1) ExitProcess(9);
    BYTE data;
    DWORD read;
    if (!ReadFile(handle,&data,1,&read,NULL) || read!=1 || data!=pattern(0) || close(handle))
        ExitProcess(10);

    if (reopen(&handle,GENERIC_READ|SYNCHRONIZE,&attrs,&io,FILE_SHARE_READ,0x60) ||
        !handle || io.Status || io.Information!=1 || close(handle))
        ExitProcess(12);
    if (zw_reopen(&handle,GENERIC_READ|SYNCHRONIZE,&attrs,&io,FILE_SHARE_READ,0x60) ||
        !handle || !ReadFile(handle,&data,1,&read,NULL) || read!=1 || data!=pattern(0) || close(handle))
        ExitProcess(13);

    WCHAR device[]=L"\\Device\\Unknown\\Endpoint";
    name=(UNICODE_STRING){sizeof(device)-sizeof(WCHAR),sizeof(device),device};
    if (zw_open(&handle,GENERIC_READ,&attrs,&io,NULL,0,0,1,0,NULL,0)!=(NTSTATUS)0xc000003a || handle)
        ExitProcess(11);
}

void start(void)
{
    check_dxgi_rtl_helpers();
    check_native_file_open();
    const DWORD file_size=70001;
    HANDLE file=CreateFileW(L"section-source.bin",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    FILE_BASIC_INFO basic;
    if (!GetFileInformationByHandleEx(file,FileBasicInfo,&basic,sizeof(basic)) ||
        basic.FileAttributes!=FILE_ATTRIBUTE_NORMAL || basic.CreationTime.QuadPart || basic.LastWriteTime.QuadPart)
        ExitProcess(49);
    check_file_name(file);
    check_positioned_read(file,file_size);
    LARGE_INTEGER offset={.QuadPart=123},zero={0},position;
    if (file==INVALID_HANDLE_VALUE || !SetFilePointerEx(file,offset,NULL,FILE_BEGIN)) ExitProcess(1);

    HANDLE section=CreateFileMappingW(file,NULL,PAGE_READONLY,0,0,NULL);
    if (!section || !SetFilePointerEx(file,zero,&position,FILE_CURRENT) || position.QuadPart!=123)
        ExitProcess(2);
    check_section_info(section,file_size);
    BYTE next;
    DWORD read;
    if (!ReadFile(file,&next,1,&read,NULL) || read!=1 || next!=pattern(123) || !CloseHandle(file))
        ExitProcess(3);

    if (MapViewOfFile(section,FILE_MAP_WRITE,0,0,0) || GetLastError()!=ERROR_ACCESS_DENIED)
        ExitProcess(4);
    const BYTE *view=MapViewOfFile(section,FILE_MAP_READ,0,0,0);
    if (!view || !CloseHandle(section)) ExitProcess(5);
    if (view[0]!=pattern(0) || view[65535]!=pattern(65535) || view[65536]!=pattern(65536) ||
        view[file_size-1]!=pattern(file_size-1) || view[file_size]!=0) ExitProcess(6);
    MEMORY_BASIC_INFORMATION memory;
    DWORD previous;
    if (!VirtualQuery(view,&memory,sizeof(memory)) || memory.Type!=MEM_MAPPED ||
        memory.Protect!=PAGE_READONLY || VirtualProtect((void *)view,4096,PAGE_READWRITE,&previous) ||
        !UnmapViewOfFile(view)) ExitProcess(7);
    ExitProcess(42);
}
