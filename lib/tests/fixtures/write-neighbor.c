#include <windows.h>
#include <winioctl.h>

#ifdef _WIN64
static const char *check_writable_section(void)
{
    const WCHAR path[]=L"mapped-cache.bin";
    const DWORD size=65536+37;
    HANDLE file=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    DWORD count;
    BYTE first=17, value;
    if (file==INVALID_HANDLE_VALUE || !WriteFile(file,&first,1,&count,NULL) || count!=1)
        return "Mapping source failed";
    HANDLE section=CreateFileMappingW(file,NULL,PAGE_READWRITE,0,size,NULL);
    LARGE_INTEGER zero={0},position;
    if (!section || !GetFileSizeEx(file,&position) || position.QuadPart!=size ||
        !SetFilePointerEx(file,zero,&position,FILE_CURRENT) || position.QuadPart!=1)
        return "Writable mapping size or cursor failed";
    BYTE *whole=MapViewOfFile(section,FILE_MAP_WRITE,0,0,0);
    BYTE *tail=MapViewOfFile(section,FILE_MAP_WRITE,0,65536,37);
    if (!whole || !tail || whole[0]!=17 || tail[36]) return "Writable mapping contents failed";
    tail[2]=99;
    if (whole[65538]!=99 || !FlushViewOfFile(tail+2,1) ||
        !SetFilePointerEx(file,zero,&position,FILE_CURRENT) || position.QuadPart!=1)
        return "Writable mapping flush failed";
    LARGE_INTEGER offset={.QuadPart=65538};
    if (!SetFilePointerEx(file,offset,NULL,FILE_BEGIN) || !ReadFile(file,&value,1,&count,NULL) ||
        count!=1 || value!=99) return "Writable mapping readback failed";
    first=42;
    if (!SetFilePointerEx(file,zero,NULL,FILE_BEGIN) || !WriteFile(file,&first,1,&count,NULL) ||
        !CloseHandle(file) || !CloseHandle(section)) return "Writable section close failed";
    if (CreateFileW(path,GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL)!=INVALID_HANDLE_VALUE ||
        GetLastError()!=ERROR_SHARING_VIOLATION) return "Mapping lost file ownership";
    tail[36]=123;
    if (!UnmapViewOfFile(tail) || !UnmapViewOfFile(whole)) return "Writable unmap failed";
    file=CreateFileW(path,GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL);
    offset.QuadPart=size-1;
    if (file==INVALID_HANDLE_VALUE || !ReadFile(file,&value,1,&count,NULL) || count!=1 || value!=42 ||
        !SetFilePointerEx(file,offset,NULL,FILE_BEGIN) ||
        !ReadFile(file,&value,1,&count,NULL) || count!=1 || value!=123 ||
        !GetFileSizeEx(file,&position) || position.QuadPart!=size)
        return "Writable mapping persistence failed";
    if (CreateFileMappingW(file,NULL,PAGE_READWRITE,0,0,NULL) || GetLastError()!=ERROR_ACCESS_DENIED ||
        !CloseHandle(file) || !DeleteFileW(path)) return "Writable mapping rights failed";
    return NULL;
}

struct progress_probe { DWORD action,reported; BOOL cancelled; };
static DWORD CALLBACK copy_progress(LARGE_INTEGER total,LARGE_INTEGER completed,LARGE_INTEGER stream,
                                    LARGE_INTEGER written,DWORD index,DWORD reason,HANDLE input,HANDLE output,
                                    void *context)
{
    struct progress_probe *probe=context;
    if (!input || !output || index!=1 || total.QuadPart!=4 || stream.QuadPart!=total.QuadPart ||
        written.QuadPart!=completed.QuadPart) return PROGRESS_CANCEL;
    if (reason==CALLBACK_STREAM_SWITCH && !completed.QuadPart && !probe->reported) probe->reported=1;
    else if (reason==CALLBACK_CHUNK_FINISHED && completed.QuadPart==4 && probe->reported==1) probe->reported=2;
    else return PROGRESS_CANCEL;
    if (probe->action==PROGRESS_QUIET) probe->cancelled=TRUE;
    return probe->action;
}
#endif

static void save_command_line(void)
{
    const WCHAR *cmd = GetCommandLineW();
    DWORD len = 0, written;
    while (cmd[len]) ++len;
    HANDLE file = CreateFileW(L"command-line.dat", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return;
    WriteFile(file, cmd, len * sizeof(*cmd), &written, NULL);
    CloseHandle(file);
}

static BOOL check_stream(void)
{
    HMODULE module=GetModuleHandleW(L"kernel32.dll");
    HANDLE (WINAPI *first)(LPCWSTR,STREAM_INFO_LEVELS,void *,DWORD)=
        (void *)GetProcAddress(module,"FindFirstStreamW");
    BOOL (WINAPI *next)(HANDLE,void *)=(void *)GetProcAddress(module,"FindNextStreamW");
    BOOL (WINAPI *close)(HANDLE)=(void *)GetProcAddress(module,"FindClose");
    WIN32_FIND_STREAM_DATA item;
    if (!first || !next || !close) return FALSE;
    if (first(L"save.dat",FindStreamInfoStandard,&item,1)!=INVALID_HANDLE_VALUE ||
        GetLastError()!=ERROR_INVALID_PARAMETER) return FALSE;
    SetLastError(0xabcd);
    HANDLE stream=first(L"save.dat",FindStreamInfoStandard,&item,0);
    if (stream==INVALID_HANDLE_VALUE || GetLastError()!=0xabcd || item.StreamSize.QuadPart!=4)
        return FALSE;
    static const WCHAR expected[]=L"::$DATA";
    for (unsigned i=0;i<ARRAYSIZE(expected);i++) if (item.cStreamName[i]!=expected[i]) return FALSE;
    return !next(stream,&item) && GetLastError()==ERROR_HANDLE_EOF && item.StreamSize.QuadPart==4 &&
           close(stream) && !next(stream,&item) && GetLastError()==ERROR_INVALID_HANDLE;
}

static const char *update(void)
{
#ifdef _WIN64
    const char *error=check_writable_section();
    if (error) return error;
#endif
    HANDLE f = CreateFileW(L"save.dat", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return "Open failed";
    BOOL exists = GetLastError() == ERROR_ALREADY_EXISTS;
    DWORD count;
    BYTE data[4];
    if (exists) {
        if (!ReadFile(f, data, 4, &count, NULL) || count != 4 ||
            data[1] != 2 || data[2] != 3 || data[3] != 4) return "Unexpected saved data";
        if (data[0] == 9) {
            CloseHandle(f);
            return "Verified";
        }
        if (data[0] != 1 || !CloseHandle(f)) return "Unexpected saved data";
        f = CreateFileA("SAVE.DAT", GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (f == INVALID_HANDLE_VALUE) return "Reopen failed";
        data[0] = 9;
        if (!WriteFile(f, data, 1, &count, NULL) || count != 1) return "Update failed";
    } else {
        data[0]=1; data[1]=2; data[2]=3; data[3]=4;
        if (!WriteFile(f, data, 2, &count, NULL) || count != 2 ||
            !WriteFile(f, data+2, 2, &count, NULL) || count != 2) return "Write failed";
    }
    if (!CloseHandle(f)) return "Close failed";
    if (!check_stream()) return "Data stream enumeration failed";
#ifdef _WIN64
    HMODULE kb = LoadLibraryW(L"kernelbase.dll");
    BOOL (WINAPI *mkdir_guest)(LPCWSTR,LPSECURITY_ATTRIBUTES) =
        kb ? (void *)GetProcAddress(kb,"CreateDirectoryW") : NULL;
    DWORD (WINAPI *attributes)(LPCWSTR) = kb ? (void *)GetProcAddress(kb, "GetFileAttributesW") : NULL;
    if (!attributes || attributes(L"save.dat") != FILE_ATTRIBUTE_NORMAL ||
        attributes(L"unwritten.dat") != INVALID_FILE_ATTRIBUTES || GetLastError() != ERROR_FILE_NOT_FOUND)
        return "Attribute query failed";
    if (!mkdir_guest || (!mkdir_guest(L"Writer-cache",NULL) && GetLastError()!=ERROR_ALREADY_EXISTS))
        return "Create directory failed";
    if (attributes(L"writer-CACHE")!=FILE_ATTRIBUTE_DIRECTORY)
        return "Directory attributes failed";
    if (mkdir_guest(L"Writer-cache",NULL) || GetLastError()!=ERROR_ALREADY_EXISTS ||
        mkdir_guest(L"save.dat",NULL) || GetLastError()!=ERROR_ALREADY_EXISTS ||
        mkdir_guest(L"absent-parent\\child",NULL) || GetLastError()!=ERROR_PATH_NOT_FOUND)
        return "Create directory collision failed";
    BOOL (WINAPI *space)(LPCWSTR,PULARGE_INTEGER,PULARGE_INTEGER,PULARGE_INTEGER) =
        (void *)GetProcAddress(kb,"GetDiskFreeSpaceExW");
    ULARGE_INTEGER available,total,free_bytes;
    if (!space || !space(NULL,&available,&total,&free_bytes) || available.QuadPart!=0x100000001ULL ||
        total.QuadPart!=0x200000003ULL || free_bytes.QuadPart!=0x100000005ULL ||
        !space(L"Writer-cache",NULL,NULL,NULL) || space(L"unwritten.dat",NULL,&total,NULL) ||
        GetLastError()!=ERROR_PATH_NOT_FOUND || total.QuadPart!=0x200000003ULL)
        return "Disk space query failed";
    BOOL (WINAPI *extended)(LPCWSTR,GET_FILEEX_INFO_LEVELS,void *) =
        (void *)GetProcAddress(kb, "GetFileAttributesExW");
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!extended || !extended(L"save.dat",GetFileExInfoStandard,&info) ||
        info.dwFileAttributes!=FILE_ATTRIBUTE_NORMAL || info.nFileSizeHigh || info.nFileSizeLow!=4)
        return "File size query failed";
    BOOL (WINAPI *handle_info)(HANDLE,BY_HANDLE_FILE_INFORMATION *) =
        (void *)GetProcAddress(kb,"GetFileInformationByHandle");
    BOOL (WINAPI *remove_file)(LPCWSTR) = (void *)GetProcAddress(kb,"DeleteFileW");
    HANDLE (WINAPI *find_file)(LPCWSTR,WIN32_FIND_DATAW *) = (void *)GetProcAddress(kb,"FindFirstFileW");
    BOOL (WINAPI *find_next)(HANDLE,WIN32_FIND_DATAW *) = (void *)GetProcAddress(kb,"FindNextFileW");
    BOOL (WINAPI *find_close)(HANDLE) = (void *)GetProcAddress(kb,"FindClose");
    HMODULE kernel32=GetModuleHandleW(L"kernel32.dll");
    UINT (WINAPI *temp_file)(LPCWSTR,LPCWSTR,UINT,LPWSTR)=(void *)GetProcAddress(kernel32,"GetTempFileNameW");
    WCHAR temp[MAX_PATH],second[MAX_PATH];
    if (!temp_file || !remove_file || temp_file(L"save.dat",L"Xaml",0,temp) || GetLastError()!=ERROR_DIRECTORY ||
        temp_file(L"Writer-cache",L"Xaml",0x1002a,temp)!=0x2a ||
        CompareStringOrdinal(temp,-1,L"Writer-cache\\Xam2A.tmp",-1,FALSE)!=CSTR_EQUAL ||
        attributes(temp)!=INVALID_FILE_ATTRIBUTES || !temp_file(L"Writer-cache",L"Xaml",0,temp) ||
        !temp_file(L"Writer-cache",L"Xaml",0,second) ||
        CompareStringOrdinal(temp,-1,second,-1,TRUE)==CSTR_EQUAL ||
        attributes(temp)!=FILE_ATTRIBUTE_NORMAL || attributes(second)!=FILE_ATTRIBUTE_NORMAL ||
        !remove_file(temp) || !remove_file(second)) return "Temporary file query failed";
    HANDLE (WINAPI *find_ex)(LPCWSTR,FINDEX_INFO_LEVELS,void *,FINDEX_SEARCH_OPS,void *,DWORD) =
        (void *)GetProcAddress(kernel32,"FindFirstFileExW");
    DWORD (WINAPI *long_path)(LPCWSTR,LPWSTR,DWORD) = (void *)GetProcAddress(kernel32,"GetLongPathNameW");
    DWORD (WINAPI *short_path)(LPCWSTR,LPWSTR,DWORD) = (void *)GetProcAddress(kernel32,"GetShortPathNameW");
    BOOL (WINAPI *handle_ex)(HANDLE,FILE_INFO_BY_HANDLE_CLASS,void *,DWORD) =
        (void *)GetProcAddress(kernel32,"GetFileInformationByHandleEx");
    BOOL (WINAPI *set_handle)(HANDLE,FILE_INFO_BY_HANDLE_CLASS,void *,DWORD) =
        (void *)GetProcAddress(kernel32,"SetFileInformationByHandle");
    void (WINAPI *delay)(DWORD) = (void *)GetProcAddress(kernel32,"Sleep");
    if (!find_ex || !long_path || !handle_ex || !set_handle || !delay) return "Extended file exports failed";
    if (long_path(L"save.dat",NULL,0)!=9) return "Long path length failed";
    WCHAR long_name[9];
    if (long_path(L"save.dat",long_name,9)!=8 || long_name[7]!=L't' || long_name[8])
        return "Long path lookup failed";
    if (!short_path || short_path(L"save.dat",NULL,0)!=9 ||
        short_path(long_name,long_name,8)!=9 || short_path(long_name,long_name,9)!=8 ||
        long_name[7]!=L't' || long_name[8] || short_path(L"",NULL,0) ||
        GetLastError()!=ERROR_BAD_PATHNAME) return "Short path lookup failed";
    f=CreateFileW(L"kernel-file-probe.tmp",GENERIC_READ|GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    BY_HANDLE_FILE_INFORMATION metadata;
    FILE_ATTRIBUTE_TAG_INFO tag;
    FILE_ID_INFO id;
    FILE_STANDARD_INFO standard;
    FILE_BASIC_INFO basic;
    if (!handle_info || !remove_file || f==INVALID_HANDLE_VALUE ||
        !WriteFile(f,data,4,&count,NULL) || count!=4 ||
        !handle_info(f,&metadata) || metadata.nFileSizeHigh || metadata.nFileSizeLow!=4 ||
        metadata.dwFileAttributes!=FILE_ATTRIBUTE_NORMAL || !metadata.nFileIndexLow ||
        !handle_ex(f,FileAttributeTagInfo,&tag,sizeof(tag)) || tag.FileAttributes!=metadata.dwFileAttributes || tag.ReparseTag ||
        !handle_ex(f,FileIdInfo,&id,sizeof(id)) || id.VolumeSerialNumber!=metadata.dwVolumeSerialNumber ||
        id.FileId.Identifier[0]!=(BYTE)metadata.nFileIndexLow ||
        !handle_ex(f,FileStandardInfo,&standard,sizeof(standard)) || standard.EndOfFile.QuadPart!=4 ||
        handle_ex(f,FileBasicInfo,&basic,sizeof(basic)-1) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        !handle_ex(f,FileBasicInfo,&basic,sizeof(basic)) || basic.FileAttributes!=metadata.dwFileAttributes ||
        basic.CreationTime.QuadPart!=0x01da000100000001LL || basic.LastAccessTime.QuadPart!=0x01da000200000002LL ||
        basic.LastWriteTime.QuadPart!=0x01da000300000003LL || basic.ChangeTime.QuadPart!=basic.LastWriteTime.QuadPart ||
        remove_file(L"kernel-file-probe.tmp") || GetLastError()!=ERROR_SHARING_VIOLATION ||
        standard.NumberOfLinks!=1) return "Handle metadata failed";
    DWORD (WINAPI *file_size)(HANDLE,DWORD *)=(void *)GetProcAddress(kernel32,"GetFileSize");
    BOOL (WINAPI *file_size_ex)(HANDLE,LARGE_INTEGER *)=(void *)GetProcAddress(kernel32,"GetFileSizeEx");
    BOOL (WINAPI *file_time)(HANDLE,FILETIME *,FILETIME *,FILETIME *)=(void *)GetProcAddress(kernel32,"GetFileTime");
    LARGE_INTEGER bytes;
    DWORD high=123;
    FILETIME created,accessed,written;
    if (!file_size || !file_size_ex || !file_time || file_size(f,&high)!=4 || high ||
        !file_size_ex(f,&bytes) || bytes.QuadPart!=4 ||
        !file_time(f,&created,&accessed,&written) ||
        created.dwLowDateTime!=1 || created.dwHighDateTime!=0x01da0001 ||
        accessed.dwLowDateTime!=2 || accessed.dwHighDateTime!=0x01da0002 ||
        written.dwLowDateTime!=3 || written.dwHighDateTime!=0x01da0003 ||
        file_size(INVALID_HANDLE_VALUE,NULL)!=INVALID_FILE_SIZE || GetLastError()!=ERROR_INVALID_HANDLE ||
        file_time(INVALID_HANDLE_VALUE,NULL,NULL,NULL) || GetLastError()!=ERROR_INVALID_HANDLE)
        return "File size or time query failed";
    BOOL (WINAPI *control)(HANDLE,DWORD,void *,DWORD,void *,DWORD,DWORD *,OVERLAPPED *) =
        (void *)GetProcAddress(kernel32,"DeviceIoControl");
    DWORD (WINAPI *file_type)(HANDLE)=(void *)GetProcAddress(kernel32,"GetFileType");
    BOOL (WINAPI *flush)(HANDLE)=(void *)GetProcAddress(kernel32,"FlushFileBuffers");
    FILE_ALLOCATED_RANGE_BUFFER request={.FileOffset.QuadPart=1,.Length.QuadPart=10},range;
    USHORT compression=1;
    if (!control || !file_type || !flush || file_type(f)!=FILE_TYPE_DISK || !flush(f) ||
        !control(f,FSCTL_GET_COMPRESSION,NULL,0,&compression,sizeof(compression),&count,NULL) ||
        count!=sizeof(compression) || compression ||
        !control(f,FSCTL_QUERY_ALLOCATED_RANGES,&request,sizeof(request),&range,sizeof(range),&count,NULL) ||
        count!=sizeof(range) || range.FileOffset.QuadPart!=1 || range.Length.QuadPart!=3 ||
        control(f,FSCTL_GET_REPARSE_POINT,NULL,0,NULL,0,&count,NULL) ||
        GetLastError()!=ERROR_NOT_A_REPARSE_POINT) return "File control failed";
    FILE_END_OF_FILE_INFO end;
    end.EndOfFile.QuadPart=2;
    if (!set_handle(f,FileEndOfFileInfo,&end,sizeof(end)) ||
        !handle_ex(f,FileStandardInfo,&standard,sizeof(standard)) || standard.EndOfFile.QuadPart!=2)
        return "Handle truncate failed";
    end.EndOfFile.QuadPart=4;
    if (!set_handle(f,FileEndOfFileInfo,&end,sizeof(end)) || !CloseHandle(f))
        return "Handle extend failed";
    HANDLE source=CreateFileW(L"kernel-file-probe.tmp",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    LARGE_INTEGER seek={.QuadPart=2},zero={0},position;
    if (source==INVALID_HANDLE_VALUE || !SetFilePointerEx(source,seek,NULL,FILE_BEGIN))
        return "Mapping source failed";
    HANDLE section=CreateFileMappingW(source,NULL,PAGE_READONLY,0,0,NULL);
    if (!section || !SetFilePointerEx(source,zero,&position,FILE_CURRENT) || position.QuadPart!=2 ||
        !CloseHandle(source)) return "Read-only section failed";
    const BYTE *map=MapViewOfFile(section,FILE_MAP_READ,0,0,0);
    if (!map || !CloseHandle(section) || map[0]!=data[0] || map[1]!=data[1] ||
        map[2] || map[3] || !UnmapViewOfFile(map)) return "Mapped file contents failed";
    WIN32_FIND_DATAW found;
    HANDLE ex=find_ex(L"kernel-file-probe.tmp",FindExInfoBasic,&found,FindExSearchNameMatch,NULL,FIND_FIRST_EX_LARGE_FETCH);
    if (!find_close || ex==INVALID_HANDLE_VALUE || found.nFileSizeLow!=4 || !find_close(ex) ||
        find_ex(L"kernel-file-probe.tmp",FindExInfoBasic,&found,FindExSearchLimitToDirectories,NULL,0)!=INVALID_HANDLE_VALUE)
        return "Extended find failed";
    HANDLE pattern=find_file ? find_file(L"kernel-file-probe.*",&found) : INVALID_HANDLE_VALUE;
    if (pattern==INVALID_HANDLE_VALUE || !find_next || found.cFileName[0]!=L'k' ||
        found.nFileSizeLow!=4 || find_next(pattern,&found) || GetLastError()!=ERROR_NO_MORE_FILES ||
        !find_close(pattern)) return "Wildcard find failed";
    pattern=find_file(L"kernel-file-probe.tmp.*",&found);
    if (pattern==INVALID_HANDLE_VALUE || found.nFileSizeLow!=4 ||
        CompareStringOrdinal(found.cFileName,-1,L"kernel-file-probe.tmp",-1,TRUE)!=CSTR_EQUAL ||
        !find_close(pattern)) return "Optional extension find failed";
    BOOL (WINAPI *copy_file)(LPCWSTR,LPCWSTR,BOOL)=(void *)GetProcAddress(kernel32,"CopyFileW");
    const WCHAR copy_path[]=L"Writer-cache\\kernel-file-probe.tmp";
    if (!copy_file || copy_file(L"kernel-file-probe.tmp",L".\\KERNEL-FILE-PROBE.TMP",FALSE) ||
        GetLastError()!=ERROR_SHARING_VIOLATION ||
        !copy_file(L"kernel-file-probe.tmp",copy_path,TRUE) ||
        copy_file(L"kernel-file-probe.tmp",copy_path,TRUE) || GetLastError()!=ERROR_FILE_EXISTS ||
        !copy_file(L"kernel-file-probe.tmp",copy_path,FALSE))
        return "File copy failed";
    BOOL (WINAPI *copy_ex)(LPCWSTR,LPCWSTR,LPPROGRESS_ROUTINE,void *,BOOL *,DWORD)=
        (void *)GetProcAddress(kernel32,"CopyFileExW");
    struct progress_probe progress={PROGRESS_CANCEL};
    BOOL cancelled=TRUE;
    if (!copy_ex || copy_ex(L"kernel-file-probe.tmp",copy_path,NULL,NULL,&cancelled,0) ||
        GetLastError()!=ERROR_REQUEST_ABORTED ||
        copy_ex(L"kernel-file-probe.tmp",copy_path,NULL,NULL,NULL,COPY_FILE_FAIL_IF_EXISTS) ||
        GetLastError()!=ERROR_FILE_EXISTS ||
        copy_ex(L"kernel-file-probe.tmp",copy_path,copy_progress,&progress,NULL,0) ||
        GetLastError()!=ERROR_REQUEST_ABORTED || progress.reported!=1 ||
        attributes(copy_path)!=INVALID_FILE_ATTRIBUTES) return "Cancelled copy kept output";
    progress=(struct progress_probe){PROGRESS_STOP};
    if (copy_ex(L"kernel-file-probe.tmp",copy_path,copy_progress,&progress,NULL,0) ||
        GetLastError()!=ERROR_REQUEST_ABORTED || progress.reported!=1 ||
        attributes(copy_path)==INVALID_FILE_ATTRIBUTES) return "Stopped copy lost output";
    progress=(struct progress_probe){PROGRESS_QUIET};
    if (copy_ex(L"kernel-file-probe.tmp",copy_path,copy_progress,&progress,&progress.cancelled,0) ||
        GetLastError()!=ERROR_REQUEST_ABORTED || !progress.cancelled ||
        attributes(copy_path)!=INVALID_FILE_ATTRIBUTES) return "Copy ignored cancellation flag";
    progress=(struct progress_probe){PROGRESS_CONTINUE};
    if (!copy_ex(L"kernel-file-probe.tmp",copy_path,copy_progress,&progress,NULL,0) ||
        progress.reported!=2) return "Copy progress not delivered";
    f=CreateFileW(copy_path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    BYTE copied[4];
    DWORD copied_size;
    BY_HANDLE_FILE_INFORMATION copy_info;
    BOOL (WINAPI *move_file)(LPCWSTR,LPCWSTR,DWORD)=(void *)GetProcAddress(kernel32,"MoveFileExW");
    BOOL (WINAPI *remove_dir)(LPCWSTR)=(void *)GetProcAddress(kernel32,"RemoveDirectoryW");
    const WCHAR moved_path[]=L"Writer-moved\\kernel-file-probe.tmp";
    if (f==INVALID_HANDLE_VALUE || !ReadFile(f,copied,sizeof(copied),&copied_size,NULL) ||
        copied_size!=sizeof(copied) || copied[0]!=data[0] || copied[1]!=2 || copied[2] || copied[3] ||
        !handle_info(f,&copy_info) || !move_file || !remove_dir ||
        move_file(copy_path,moved_path,0) || GetLastError()!=ERROR_SHARING_VIOLATION ||
        !CloseHandle(f)) return "Copied content failed";
    WCHAR directory[MAX_PATH],other_drive[]=L"D:\\kernel-file-probe.tmp";
    if (!GetCurrentDirectoryW(ARRAYSIZE(directory),directory)) return "Missing writer directory";
    if (directory[0]==L'D' || directory[0]==L'd') other_drive[0]=L'E';
    if (remove_dir(L".") || GetLastError()!=ERROR_CURRENT_DIRECTORY ||
        remove_dir(L"Writer-cache") || GetLastError()!=ERROR_DIR_NOT_EMPTY ||
        !mkdir_guest(L"Writer-moved",NULL) ||
        move_file(copy_path,other_drive,0) || GetLastError()!=ERROR_NOT_SAME_DEVICE ||
        !copy_file(L"kernel-file-probe.tmp",moved_path,TRUE) ||
        move_file(copy_path,moved_path,0) || GetLastError()!=ERROR_ALREADY_EXISTS ||
        !move_file(copy_path,moved_path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH) ||
        attributes(copy_path)!=INVALID_FILE_ATTRIBUTES || !remove_dir(L"Writer-cache\\"))
        return "File move or directory removal failed";
    f=CreateFileW(moved_path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (f==INVALID_HANDLE_VALUE || !handle_info(f,&metadata) || metadata.nFileIndexLow!=copy_info.nFileIndexLow ||
        !CloseHandle(f) || !remove_file(moved_path) || !remove_dir(L"Writer-moved"))
        return "Moved content identity failed";
    BOOLEAN (WINAPI *symlink)(LPCWSTR,LPCWSTR,DWORD)=(void *)GetProcAddress(kernel32,"CreateSymbolicLinkW");
    const WCHAR alias[]=L"Writer-cache\\sample-link";
    if (!symlink || !mkdir_guest(L"Writer-cache",NULL) || !symlink(alias,L"..\\kernel-file-probe.tmp",0) ||
        symlink(alias,L"missing",0) || GetLastError()!=ERROR_ALREADY_EXISTS) return "Link creation failed";
    HANDLE linked=CreateFileW(alias,GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL);
    BYTE probe[4];
    if (linked==INVALID_HANDLE_VALUE || !ReadFile(linked,probe,sizeof(probe),&count,NULL) ||
        count!=4 || probe[0]!=data[0] || probe[1]!=data[1] ||
        CreateFileW(L"kernel-file-probe.tmp",GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL)!=INVALID_HANDLE_VALUE ||
        GetLastError()!=ERROR_SHARING_VIOLATION || !CloseHandle(linked) || !remove_file(alias) ||
        !remove_dir(L"Writer-cache"))
        return "Link resolution failed";
    HANDLE search=find_file ? find_file(L"kernel-file-probe.tmp",&found) : INVALID_HANDLE_VALUE;
    if (!find_next || !find_close || search==INVALID_HANDLE_VALUE || found.cFileName[0]!=L'k' ||
        found.nFileSizeHigh || found.nFileSizeLow!=4 || find_next(search,&found) ||
        GetLastError()!=ERROR_NO_MORE_FILES || !find_close(search) || find_close(search) ||
        GetLastError()!=ERROR_INVALID_HANDLE || !remove_file(L"kernel-file-probe.tmp") ||
        attributes(L"kernel-file-probe.tmp")!=INVALID_FILE_ATTRIBUTES || GetLastError()!=ERROR_FILE_NOT_FOUND)
        return "Find and delete failed";
    const ULONGLONG before=GetTickCount64();
    const DWORD saved_error=GetLastError();
    delay(20);
    if (GetTickCount64()-before<10 || GetLastError()!=saved_error) return "Guest sleep failed";
#endif
    return exists ? "Updated" : "Created";
}

static LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(hwnd,msg,wp,lp);
}
void start(void)
{
    save_command_line();
    const char *title = update();
    WNDCLASSA cls = {.lpfnWndProc=procedure,.lpszClassName="Writer"};
    RegisterClassA(&cls);
    CreateWindowExA(0,cls.lpszClassName,title,WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                    0,0,320,180,NULL,NULL,NULL,NULL);
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(0);
}
