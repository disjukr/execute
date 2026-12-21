#define _KERNEL32_
#define DECLSPEC_HOTPATCH
#include <windows.h>
#include <winioctl.h>
#include <ntstatus.h>
#include <intrin.h>
#include <limits.h>
#include "nls.inc"

#define TRACE(...) ((void)0)
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
static size_t wide_length(const WCHAR *);
ULONGLONG WINAPI ExecuteGuestGetTickCount64(void);
typedef struct { ULONG_PTR Type, Name; WORD Language; } LDR_RESOURCE_INFO;
__declspec(dllimport) void *WINAPI RtlGetCurrentPeb(void);
__declspec(dllimport) ULONG WINAPI RtlNtStatusToDosErrorNoTeb(NTSTATUS);
__declspec(dllimport) NTSTATUS WINAPI RtlWaitOnAddress(const void *,const void *,SIZE_T,const LARGE_INTEGER *);
#include "kernelbase-utc-time.h"
#include "kernelbase-filetime-to-systemtime.h"

/* Wine's Win32 last error is the AMD64 guest TEB's LastErrorValue,
 * separate from LastStatusValue. Use the same slot as the resource APIs
 * and the compact Kernel32/NTDLL accessors; never cache a process value. */
enum { TEB_LAST_ERROR_VALUE = 0x68 };
DWORD WINAPI GetLastError(void) { return __readgsdword(TEB_LAST_ERROR_VALUE); }
void WINAPI SetLastError(DWORD code) { __writegsdword(TEB_LAST_ERROR_VALUE,code); }

static void resource_error(DWORD code) { SetLastError(code); }
#include "current-directory.h"
#include "kernelbase-error-mode.h"
DWORD WINAPI GetCurrentDirectoryW(DWORD capacity,LPWSTR output)
{
    if (capacity && !output) { resource_error(ERROR_INVALID_PARAMETER); return 0; }
    DWORD result=get_current_directory(capacity,output);
    if (!result) resource_error(ERROR_PATH_NOT_FOUND);
    return result;
}
#include "kernelbase-full-path.h"
#include "../extended-drive.h"
int guest_search_path_type(const WCHAR *path) { return full_path_dos_type(path); }
BOOL WINAPI SetCurrentDirectoryW(LPCWSTR input)
{
    WCHAR path[GUEST_CWD_CAPACITY];
    DWORD length=GetFullPathNameW(input,GUEST_CWD_CAPACITY,path,NULL);
    if (!length) return FALSE;
    if (length>=GUEST_CWD_CAPACITY) {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return FALSE;
    }
    DWORD attrs=GetFileAttributesW(path);
    if (attrs==INVALID_FILE_ATTRIBUTES) return FALSE;
    if (!(attrs&FILE_ATTRIBUTE_DIRECTORY)) {
        SetLastError(ERROR_DIRECTORY);
        return FALSE;
    }
    /* Drive roots are the CWD namespace represented by the guest PEB adapter. */
    if (extended_drive_path(path)) {
        length-=4;
        for (DWORD i=0;i<=length;++i) path[i]=path[i+4];
    }
    if (length<3 || !full_path_is_drive(path[0]) || path[1]!=L':' || path[2]!=L'\\') {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    DWORD result=store_guest_directory(path,length);
    if (result) SetLastError(result);
    return !result;
}
#include "../../process/process-services.h"
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);

#include "kernelbase-power-request.h"

LSTATUS WINAPI execute_RegNotifyChangeKeyValue(HKEY key,BOOL subtree,DWORD filter,HANDLE event,BOOL asynchronous)
{
    const DWORD changes=REG_NOTIFY_CHANGE_NAME|REG_NOTIFY_CHANGE_ATTRIBUTES|
        REG_NOTIFY_CHANGE_LAST_SET|REG_NOTIFY_CHANGE_SECURITY;
    const DWORD thread_agnostic=0x10000000; /* REG_NOTIFY_THREAD_AGNOSTIC */
    if (!(filter&changes) || (filter&~(changes|thread_agnostic))) return ERROR_INVALID_PARAMETER;
    if (!key || (asynchronous && !event)) return ERROR_INVALID_HANDLE;
    /* Wine's RegNotifyChangeKeyValue uses NtNotifyChangeKey. The guest
     * registry broker supplies the wait and signals the Wine event object. */
    struct { HKEY key; HANDLE event; DWORD filter,subtree,asynchronous; } request={
        key,asynchronous ? event : NULL,filter,!!subtree,!!asynchronous
    };
    NTSTATUS status=GuiRequest(NULL,GUI_REGISTRY_NOTIFY,0,(unsigned *)&request);
    return status<0 ? RtlNtStatusToDosErrorNoTeb(status) : status;
}

#include "kernelbase-exact-find.h"
#include "kernelbase-restart.h"
#include "kernelbase-console.h"

/* The guest has no dynamic CFG target registry. Never report a policy
 * update or mark any caller-supplied entry as processed. */
BOOL WINAPI SetProcessValidCallTargets(HANDLE process,void *address,SIZE_T length,
                                       ULONG count,PCFG_CALL_TARGET_INFO targets)
{
    SetLastError(!process ? ERROR_INVALID_HANDLE :
        (!address || !length || !count || !targets) ? ERROR_INVALID_PARAMETER : ERROR_NOT_SUPPORTED);
    return FALSE;
}

__declspec(dllimport) NTSTATUS WINAPI LdrUnloadDll(HMODULE);
static BOOL free_datafile(HMODULE);
static HMODULE load_datafile(LPCWSTR,BOOL);

BOOL WINAPI FreeLibrary(HMODULE module)
{
    if ((ULONG_PTR)module&3) return free_datafile(module);
    if (!module || ((ULONG_PTR)module&3)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    const NTSTATUS status=LdrUnloadDll(module);
    if (status<0) SetLastError(RtlNtStatusToDosErrorNoTeb(status));
    return status>=0;
}

void WINAPI OutputDebugStringW(LPCWSTR text)
{
    if (!text) return;
    const DWORD error=GetLastError();
    GuiRequest(NULL,GUI_DEBUG_STRING,0,(unsigned *)text);
    SetLastError(error);
}

void WINAPI OutputDebugStringA(LPCSTR text)
{
    if (!text) return;
    const DWORD error=GetLastError();
    GuiRequest(NULL,GUI_DEBUG_STRING,1,(unsigned *)text);
    SetLastError(error);
}

/* Wine's RtlRunOnceInitialize clears the same word read by the existing
 * guest InitOnceBeginInitialize and InitOnceComplete implementations. */
void WINAPI InitOnceInitialize(PINIT_ONCE once)
{
    once->Ptr=NULL;
}

static BOOL process_mitigation(BOOL set,PROCESS_MITIGATION_POLICY policy,void *buffer,SIZE_T length)
{
    if (!buffer || length!=sizeof(DWORD)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD error=GuiRequest((HWND)(ULONG_PTR)set,GUI_PROCESS_MITIGATION,policy,(unsigned *)buffer);
    if (error) SetLastError(error);
    return !error;
}

BOOL WINAPI SetProcessMitigationPolicy(PROCESS_MITIGATION_POLICY policy,void *buffer,SIZE_T length)
{
    return process_mitigation(TRUE,policy,buffer,length);
}

BOOL WINAPI GetProcessMitigationPolicy(HANDLE process,PROCESS_MITIGATION_POLICY policy,
                                       void *buffer,SIZE_T length)
{
    if (process!=GetCurrentProcess()) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (policy==ProcessMitigationOptionsMask) {
        /* Guest instruction fetch enforces DEP on every process. The mask
         * describes creation policies that this runtime can honor. */
        const ULONG64 mask[2]={PROCESS_CREATION_MITIGATION_POLICY_DEP_ENABLE,0};
        if (!buffer || (length!=sizeof(mask[0]) && length!=sizeof(mask))) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        memcpy(buffer,mask,length);
        return TRUE;
    }
    if (policy!=ProcessDEPPolicy) return process_mitigation(FALSE,policy,buffer,length);
    if (!buffer || length!=sizeof(PROCESS_MITIGATION_DEP_POLICY)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    PROCESS_MITIGATION_DEP_POLICY result={0};
    /* AMD64 and WoW64 guest instruction fetch both require mapped execute
     * permission. The address space has no disable-DEP or ATL thunk mode. */
    result.Enable=TRUE;
    result.DisableAtlThunkEmulation=TRUE;
    result.Permanent=TRUE;
    *(PROCESS_MITIGATION_DEP_POLICY *)buffer=result;
    return TRUE;
}

/* GetFullPathNameW has its own lexical rules. In file operations the
 * extended prefix suppresses those rules, including trimming dots/spaces.
 * The provider validates the original spelling before touching any file. */
static BOOL file_name_length(LPCWSTR name,DWORD *length)
{
    DWORD n=0;
    while (n<full_path_limit && name[n]) ++n;
    if (n==full_path_limit) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return FALSE; }
    if (length) *length=n;
    return TRUE;
}

static LPCWSTR file_operation_path(LPCWSTR name,WCHAR *absolute,DWORD *length)
{
    if (name[0]=='\\' && name[1]=='\\' && name[2]=='?' && name[3]=='\\')
        return file_name_length(name,length) ? name : NULL;
    DWORD n=GetFullPathNameW(name,MAX_PATH,absolute,NULL);
    if (!n) return NULL;
    if (n>=MAX_PATH) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return NULL; }
    if (length) *length=n;
    return absolute;
}

static BOOL file_operation_pair(LPCWSTR first,LPCWSTR second,WCHAR absolute[2][MAX_PATH],LPCWSTR paths[2])
{
    paths[0]=file_operation_path(first,absolute[0],NULL);
    if (!paths[0]) return FALSE;
    paths[1]=file_operation_path(second,absolute[1],NULL);
    return !!paths[1];
}

BOOL WINAPI CreateDirectoryW(LPCWSTR name,LPSECURITY_ATTRIBUTES security)
{
    if (!name || !*name) { SetLastError(ERROR_PATH_NOT_FOUND); return FALSE; }
    if (security && security->lpSecurityDescriptor) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    WCHAR absolute[MAX_PATH];
    LPCWSTR path=file_operation_path(name,absolute,NULL);
    if (!path) return FALSE;
    DWORD status=GuiRequest(NULL,GUI_CREATE_DIRECTORY,0,(unsigned *)path);
    if (status) SetLastError(status);
    return !status;
}

/* The guest broker installs the directory subscription before returning the
 * notification handle. Its manual-reset event is rearmed by FindNext. */
HANDLE WINAPI FindFirstChangeNotificationW(LPCWSTR name,BOOL subtree,DWORD filter)
{
    struct { DWORD filter, subtree; LPCWSTR path; } request;
    if (!name || !*name) { SetLastError(ERROR_PATH_NOT_FOUND); return INVALID_HANDLE_VALUE; }
    WCHAR absolute[MAX_PATH];
    request.path=file_operation_path(name,absolute,NULL);
    if (!request.path) return INVALID_HANDLE_VALUE;
    request.filter=filter;
    request.subtree=!!subtree;
    HANDLE event=CreateEventW(NULL,TRUE,FALSE,NULL);
    if (!event) return INVALID_HANDLE_VALUE;
    DWORD status=GuiRequest(event,GUI_FIND_DIRECTORY_CHANGES,0,(unsigned *)&request);
    if (!status) return event;
    CloseHandle(event);
    SetLastError(status);
    return INVALID_HANDLE_VALUE;
}

BOOL WINAPI FindNextChangeNotification(HANDLE event)
{
    if ((ULONG_PTR)event>MAXDWORD || !event) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    DWORD status=GuiRequest(event,GUI_FIND_DIRECTORY_CHANGES,1,NULL);
    if (status) SetLastError(status);
    return !status;
}

BOOL WINAPI DeleteFileW(LPCWSTR name)
{
    if (!name || !*name) { SetLastError(ERROR_PATH_NOT_FOUND); return FALSE; }
    WCHAR absolute[MAX_PATH];
    DWORD length;
    LPCWSTR path=file_operation_path(name,absolute,&length);
    if (!path) return FALSE;
    if (path[length-1]==L'\\') { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    const DWORD status=GuiRequest(NULL,GUI_FILE_DELETE,0,(unsigned *)path);
    if (status) SetLastError(status);
    return !status;
}

BOOL WINAPI MoveFileExW(LPCWSTR source,LPCWSTR destination,DWORD flags)
{
    if (!source || !*source || !destination || !*destination) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (flags&~(MOVEFILE_REPLACE_EXISTING|MOVEFILE_COPY_ALLOWED|MOVEFILE_WRITE_THROUGH)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    WCHAR absolute[2][MAX_PATH];
    LPCWSTR paths[2];
    if (!file_operation_pair(source,destination,absolute,paths)) return FALSE;
    DWORD status=GuiRequest(NULL,GUI_FILE_MOVE,!!(flags&MOVEFILE_REPLACE_EXISTING),(unsigned *)paths);
    if (status) SetLastError(status);
    return !status;
}

/* Apply Wine's attribute and exclusive-open checks before replacing either
 * name. The guest file provider can rename over a closed target directly. */
BOOL WINAPI ReplaceFileW(LPCWSTR replaced,LPCWSTR replacement,LPCWSTR backup,DWORD flags,
                         void *exclude,void *reserved)
{
    if (!replaced || !replacement || exclude || reserved) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (flags&~(REPLACEFILE_IGNORE_MERGE_ERRORS|REPLACEFILE_IGNORE_ACL_ERRORS)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    DWORD attrs=GetFileAttributesW(replaced);
    if (attrs==INVALID_FILE_ATTRIBUTES) return FALSE;
    if (attrs&(FILE_ATTRIBUTE_READONLY|FILE_ATTRIBUTE_DIRECTORY)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    HANDLE file=CreateFileW(replacement,GENERIC_READ|GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL);
    if (file==INVALID_HANDLE_VALUE) return FALSE;
    CloseHandle(file);
    if (!backup) return MoveFileExW(replacement,replaced,MOVEFILE_REPLACE_EXISTING);
    if (!MoveFileExW(replaced,backup,MOVEFILE_REPLACE_EXISTING)) return FALSE;
    if (MoveFileExW(replacement,replaced,0)) return TRUE;
    DWORD error=GetLastError();
    MoveFileExW(backup,replaced,0);
    SetLastError(error);
    return FALSE;
}

/* Wine CreateHardLinkW sets FileLinkInformation on the existing file. The
 * browser provider links the existing file object under the requested name. */
BOOL WINAPI CreateHardLinkW(LPCWSTR name,LPCWSTR existing,LPSECURITY_ATTRIBUTES security)
{
    if (!name || !*name || !existing || !*existing) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (security) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    WCHAR absolute[2][MAX_PATH];
    LPCWSTR paths[2];
    if (!file_operation_pair(name,existing,absolute,paths)) return FALSE;
    DWORD status=GuiRequest(NULL,GUI_FILE_HARD_LINK,0,(unsigned *)paths);
    if (status) SetLastError(status);
    return !status;
}

BOOL WINAPI RemoveDirectoryW(LPCWSTR name)
{
    if (!name || !*name) { SetLastError(ERROR_PATH_NOT_FOUND); return FALSE; }
    WCHAR absolute[MAX_PATH];
    DWORD length;
    LPCWSTR path=file_operation_path(name,absolute,&length);
    if (!path) return FALSE;
    WCHAR cwd[MAX_PATH];
    DWORD current=GetCurrentDirectoryW(MAX_PATH,cwd);
    if (current && current<MAX_PATH) {
        LPCWSTR compare=path;
        if (extended_drive_path(compare)) { compare+=4; length-=4; }
        if (length>3 && compare[length-1]==L'\\') --length;
        while (current>3 && cwd[current-1]==L'\\') --current;
        if (CompareStringOrdinal(compare,length,cwd,current,TRUE)==CSTR_EQUAL) {
            SetLastError(ERROR_CURRENT_DIRECTORY);
            return FALSE;
        }
    }
    DWORD status=GuiRequest(NULL,GUI_REMOVE_DIRECTORY,0,(unsigned *)path);
    if (status) SetLastError(status);
    return !status;
}

static BOOL file_range_lock(HANDLE file,DWORD low,DWORD high,DWORD size_low,DWORD size_high,DWORD flags)
{
    if ((ULONG_PTR)file>MAXDWORD) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    unsigned range[]={low,high,size_low,size_high,flags};
    DWORD status=GuiRequest(NULL,GUI_FILE_RANGE_LOCK,(ULONG_PTR)file,range);
    if (status) SetLastError(status);
    return !status;
}

BOOL WINAPI LockFile(HANDLE file,DWORD low,DWORD high,DWORD size_low,DWORD size_high)
{
    return file_range_lock(file,low,high,size_low,size_high,FALSE);
}

BOOL WINAPI UnlockFile(HANDLE file,DWORD low,DWORD high,DWORD size_low,DWORD size_high)
{
    return file_range_lock(file,low,high,size_low,size_high,TRUE);
}

static BOOL file_range_ex(HANDLE file,DWORD flags,DWORD reserved,DWORD low,DWORD high,OVERLAPPED *io)
{
    if (!io || reserved) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    BOOL ret=file_range_lock(file,io->Offset,io->OffsetHigh,low,high,flags);
    DWORD error=ret ? 0 : GetLastError();
    io->InternalHigh=0;
    io->Internal=ret ? STATUS_SUCCESS : error==ERROR_LOCK_VIOLATION ? STATUS_FILE_LOCK_CONFLICT :
        error==ERROR_NOT_LOCKED ? STATUS_RANGE_NOT_LOCKED : error==ERROR_INVALID_HANDLE ? STATUS_INVALID_HANDLE :
        error==ERROR_ACCESS_DENIED ? STATUS_ACCESS_DENIED : STATUS_INVALID_PARAMETER;
    if (io->hEvent && ((ULONG_PTR)io->hEvent&~1ull)) SetEvent((HANDLE)((ULONG_PTR)io->hEvent&~1ull));
    if (!ret) SetLastError(error);
    return ret;
}

BOOL WINAPI LockFileEx(HANDLE file,DWORD flags,DWORD reserved,DWORD low,DWORD high,OVERLAPPED *io)
{
    if (flags&~(LOCKFILE_EXCLUSIVE_LOCK|LOCKFILE_FAIL_IMMEDIATELY)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD mode=(flags&LOCKFILE_EXCLUSIVE_LOCK ? 0 : 2) | (flags&LOCKFILE_FAIL_IMMEDIATELY ? 0 : 4);
    return file_range_ex(file,mode,reserved,low,high,io);
}

BOOL WINAPI UnlockFileEx(HANDLE file,DWORD reserved,DWORD low,DWORD high,OVERLAPPED *io)
{
    return file_range_ex(file,1,reserved,low,high,io);
}

BOOL WINAPI GetFileInformationByHandle(HANDLE file,BY_HANDLE_FILE_INFORMATION *info)
{
    if (!info) { SetLastError(ERROR_NOACCESS); return FALSE; }
    if ((ULONG_PTR)file>MAXDWORD) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    const DWORD status=GuiRequest(NULL,GUI_FILE_HANDLE_STAT,(ULONG_PTR)file,(unsigned *)info);
    if (status) SetLastError(status);
    return !status;
}

BOOL WINAPI GetFileTime(HANDLE file,FILETIME *creation,FILETIME *access,FILETIME *write)
{
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(file,&info)) return FALSE;
    if (creation) *creation=info.ftCreationTime;
    if (access) *access=info.ftLastAccessTime;
    if (write) *write=info.ftLastWriteTime;
    return TRUE;
}

static void format_temp_leaf(WCHAR *leaf,UINT unique)
{
    static const WCHAR digits[]=L"0123456789ABCDEF";
    WCHAR hexadecimal[4];
    unsigned count=0;
    do {
        hexadecimal[count++]=digits[unique&15];
        unique>>=4;
    } while (unique);
    while (count) *leaf++=hexadecimal[--count];
    memcpy(leaf,L".tmp",sizeof(L".tmp"));
}

UINT WINAPI GetTempFileNameW(LPCWSTR path,LPCWSTR prefix,UINT unique,LPWSTR output)
{
    if (!path || !output) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    const size_t length=wide_length(path);
    if (length>MAX_PATH-14) { SetLastError(ERROR_BUFFER_OVERFLOW); return 0; }
    const DWORD attrs=GetFileAttributesW(path);
    if (attrs==INVALID_FILE_ATTRIBUTES || !(attrs&FILE_ATTRIBUTE_DIRECTORY)) {
        SetLastError(ERROR_DIRECTORY);
        return 0;
    }

    WCHAR candidate[MAX_PATH];
    memcpy(candidate,path,length*sizeof(*path));
    WCHAR *leaf=candidate+length;
    if (leaf==candidate || leaf[-1]!=L'\\') *leaf++=L'\\';
    if (prefix) for (unsigned i=0;i<3 && prefix[i];++i) *leaf++=prefix[i];

    unique &= 0xffff;
    if (!unique) {
        unique=ExecuteGuestGetTickCount64()&0xffff;
        if (!unique) unique=1;
        const UINT first=unique;
        do {
            format_temp_leaf(leaf,unique);
            HANDLE file=CreateFileW(candidate,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
            if (file!=INVALID_HANDLE_VALUE) {
                if (!CloseHandle(file)) return 0;
                memcpy(output,candidate,(wide_length(candidate)+1)*sizeof(*output));
                return unique;
            }
            const DWORD error=GetLastError();
            if (error!=ERROR_FILE_EXISTS && error!=ERROR_ALREADY_EXISTS && error!=ERROR_SHARING_VIOLATION) return 0;
            if (++unique>0xffff) unique=1;
        } while (unique!=first);
        SetLastError(ERROR_FILE_EXISTS);
        return 0;
    }
    format_temp_leaf(leaf,unique);
    memcpy(output,candidate,(wide_length(candidate)+1)*sizeof(*output));
    return unique;
}

BOOLEAN WINAPI CreateSymbolicLinkW(LPCWSTR link,LPCWSTR target,DWORD flags)
{
    if (!link || !*link || !target || !*target || (flags&~3u)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (flags&SYMBOLIC_LINK_FLAG_DIRECTORY) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    WCHAR absolute[MAX_PATH];
    /* A relative target belongs to the link directory, even after a rename. */
    LPCWSTR paths[2]={file_operation_path(link,absolute,NULL),target};
    if (!paths[0] || !file_name_length(target,NULL)) return FALSE;
    DWORD status=GuiRequest(NULL,GUI_FILE_LINK,0,(unsigned *)paths);
    if (status) SetLastError(status);
    return !status;
}

/* Wine kernelbase/sync.c creates a private pair in NPFS. The process
 * broker can create the two ends together without publishing a name. */
static BOOL pipe_operation(unsigned op,DWORD *args)
{
    DWORD error=GuiRequest(NULL,GUI_PIPE,op,(unsigned *)args);
    if (error) SetLastError(error);
    return !error;
}

BOOL WINAPI CreatePipe(HANDLE *read_pipe,HANDLE *write_pipe,SECURITY_ATTRIBUTES *sa,DWORD size)
{
    if (!read_pipe || !write_pipe) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *read_pipe=*write_pipe=INVALID_HANDLE_VALUE;
    if (sa && sa->lpSecurityDescriptor) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    DWORD args[]={size,sa && sa->bInheritHandle};
    if (!pipe_operation(0,args)) return FALSE;
    *read_pipe=ULongToHandle(args[0]);
    *write_pipe=ULongToHandle(args[1]);
    return TRUE;
}

static BOOL is_pipe_handle(HANDLE file)
{
    return ((ULONG_PTR)file & ~(ULONG_PTR)0x0ffffffc)==0x50000003;
}

static BOOL pipe_process_id(HANDLE file,ULONG *pid,BOOL server)
{
    if (!pid || !is_pipe_handle(file)) {
        SetLastError(!pid ? ERROR_INVALID_PARAMETER : ERROR_INVALID_HANDLE);
        return FALSE;
    }
    DWORD args[]={HandleToULong(file),server};
    if (!pipe_operation(14,args)) return FALSE;
    *pid=args[0];
    return TRUE;
}

BOOL WINAPI GetNamedPipeClientProcessId(HANDLE file,ULONG *pid)
{
    return pipe_process_id(file,pid,FALSE);
}

BOOL WINAPI GetNamedPipeServerProcessId(HANDLE file,ULONG *pid)
{
    return pipe_process_id(file,pid,TRUE);
}

DWORD WINAPI GetFileType(HANDLE file)
{
    if (is_pipe_handle(file)) {
        DWORD args[]={HandleToULong(file),0,0};
        if (!pipe_operation(1,args)) return FILE_TYPE_UNKNOWN;
        return args[1] ? FILE_TYPE_CHAR : FILE_TYPE_PIPE;
    }
    if (is_console_output(file)) {
        DWORD status=GuiRequest(NULL,GUI_CONSOLE_OUTPUT,(ULONG_PTR)file,NULL);
        if (!status || status==ERROR_ACCESS_DENIED) return FILE_TYPE_CHAR;
        SetLastError(status);
        return FILE_TYPE_UNKNOWN;
    }
    FILE_STANDARD_INFO info;
    return GetFileInformationByHandleEx(file,FileStandardInfo,&info,sizeof(info))
        ? FILE_TYPE_DISK : FILE_TYPE_UNKNOWN;
}

BOOL WINAPI FlushFileBuffers(HANDLE file)
{
    DWORD error=(ULONG_PTR)file>MAXDWORD ? ERROR_INVALID_HANDLE :
        GuiRequest(NULL,GUI_FILE_FLUSH,(ULONG_PTR)file,NULL);
    if (error) SetLastError(error);
    return !error;
}

/* The scoped filesystem stores ordinary, uncompressed, non-sparse files. */
BOOL WINAPI DeviceIoControl(HANDLE file,DWORD code,void *input,DWORD in_size,
                            void *output,DWORD out_size,DWORD *returned,OVERLAPPED *overlapped)
{
    if (returned) *returned=0;
    if (overlapped) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    if ((code>>16)==0x50 && is_pipe_handle(file))
        return console_request(file,code,input,in_size,NULL,0,output,out_size,returned);
    FILE_STANDARD_INFO info;
    if (!GetFileInformationByHandleEx(file,FileStandardInfo,&info,sizeof(info))) return FALSE;
    switch (code) {
    case FSCTL_GET_COMPRESSION:
        if (!output || out_size<sizeof(USHORT)) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
        *(USHORT *)output=COMPRESSION_FORMAT_NONE;
        if (returned) *returned=sizeof(USHORT);
        return TRUE;
    case FSCTL_QUERY_ALLOCATED_RANGES: {
        FILE_ALLOCATED_RANGE_BUFFER *range=input, *result=output;
        if (!input || in_size<sizeof(*range) || range->FileOffset.QuadPart<0 || range->Length.QuadPart<0) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        LONGLONG start=range->FileOffset.QuadPart, length=range->Length.QuadPart;
        if (!length || start>=info.EndOfFile.QuadPart) return TRUE;
        if (!result || out_size<sizeof(*result)) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
        result->FileOffset.QuadPart=start;
        result->Length.QuadPart=min(length,info.EndOfFile.QuadPart-start);
        if (returned) *returned=sizeof(*result);
        return TRUE;
    }
    case FSCTL_GET_REPARSE_POINT: SetLastError(ERROR_NOT_A_REPARSE_POINT); return FALSE;
    default: SetLastError(ERROR_INVALID_FUNCTION); return FALSE;
    }
}

/* Wine kernelbase/file.c copies ordinary data in 64 KiB blocks. */
static BOOL copy_guest_file(LPCWSTR source,LPCWSTR destination,BOOL fail_if_exists,BOOL preserve_metadata,
                            LPPROGRESS_ROUTINE progress,void *context,volatile const BOOL *abort)
{
    if (!source || !destination) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (abort && *abort) {
        SetLastError(ERROR_REQUEST_ABORTED);
        return FALSE;
    }
    const DWORD capacity=65536;
    BYTE *buffer=HeapAlloc(GetProcessHeap(),0,capacity);
    if (!buffer) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    /* Deny writes to the source while copying. The shared provider checks
     * the normalized path identity before opening or truncating the target. */
    HANDLE input=CreateFileW(source,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    HANDLE output=INVALID_HANDLE_VALUE;
    DWORD error=ERROR_SUCCESS;
    if (input==INVALID_HANDLE_VALUE) error=GetLastError();
    else {
        output=CreateFileW(destination,GENERIC_WRITE,FILE_SHARE_READ,NULL,
                           fail_if_exists ? CREATE_NEW : CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
        if (output==INVALID_HANDLE_VALUE) error=GetLastError();
    }
    LARGE_INTEGER total={0},done={0};
    BOOL cancel=FALSE;
    if (progress && !error && !GetFileSizeEx(input,&total)) error=GetLastError();
    while (!error) {
        if (progress) {
            DWORD action=progress(total,done,total,done,1,done.QuadPart ? CALLBACK_CHUNK_FINISHED :
                                  CALLBACK_STREAM_SWITCH,input,output,context);
            if (action==PROGRESS_CANCEL || action==PROGRESS_STOP) {
                cancel=action==PROGRESS_CANCEL;
                error=ERROR_REQUEST_ABORTED;
                break;
            }
            if (action==PROGRESS_QUIET) progress=NULL;
        }
        if (abort && *abort) {
            cancel=TRUE;
            error=ERROR_REQUEST_ABORTED;
            break;
        }
        DWORD count;
        if (!ReadFile(input,buffer,capacity,&count,NULL)) { error=GetLastError(); break; }
        if (!count) break;
        DWORD offset=0;
        while (offset<count) {
            DWORD written;
            if (!WriteFile(output,buffer+offset,count-offset,&written,NULL)) {
                error=GetLastError();
                break;
            }
            if (!written) { error=ERROR_WRITE_FAULT; break; }
            offset+=written;
            done.QuadPart+=written;
        }
    }
    DWORD attributes=0;
    if (preserve_metadata && !error) {
        BY_HANDLE_FILE_INFORMATION info;
        if (GetFileInformationByHandle(input,&info)) {
            SetFileTime(output,&info.ftCreationTime,&info.ftLastAccessTime,&info.ftLastWriteTime);
            attributes=info.dwFileAttributes & FILE_ATTRIBUTE_READONLY;
        }
    }
    if (attributes && !error) SetFileAttributesW(destination,attributes);
    if (output!=INVALID_HANDLE_VALUE && !CloseHandle(output) && !error) error=GetLastError();
    if (input!=INVALID_HANDLE_VALUE) CloseHandle(input);
    if (cancel) DeleteFileW(destination);
    HeapFree(GetProcessHeap(),0,buffer);
    SetLastError(error);
    return !error;
}

BOOL WINAPI CopyFileW(LPCWSTR source,LPCWSTR destination,BOOL fail_if_exists)
{
    return copy_guest_file(source,destination,fail_if_exists,FALSE,NULL,NULL,NULL);
}

BOOL WINAPI CopyFileExW(LPCWSTR source,LPCWSTR destination,LPPROGRESS_ROUTINE progress,
                        LPVOID context,LPBOOL cancel,DWORD flags)
{
    /* The provider exposes a single data stream with synchronous reads. */
    if (flags&~(COPY_FILE_FAIL_IF_EXISTS|COPY_FILE_ALLOW_DECRYPTED_DESTINATION|COPY_FILE_NO_BUFFERING)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    return copy_guest_file(source,destination,flags&COPY_FILE_FAIL_IF_EXISTS,TRUE,progress,context,cancel);
}

BOOL WINAPI MoveFileWithProgressW(LPCWSTR source,LPCWSTR destination,LPPROGRESS_ROUTINE progress,
                                  LPVOID context,DWORD flags)
{
    if (MoveFileExW(source,destination,flags)) return TRUE;
    if (!(flags&MOVEFILE_COPY_ALLOWED) || GetLastError()!=ERROR_NOT_SAME_DEVICE) return FALSE;
    if (!copy_guest_file(source,destination,!(flags&MOVEFILE_REPLACE_EXISTING),TRUE,progress,context,NULL))
        return FALSE;
    /* MoveFileEx leaves both copies if the source cannot be deleted. */
    DeleteFileW(source);
    return TRUE;
}

BOOL WINAPI SetLocalTime(const SYSTEMTIME *time)
{
    FILETIME value;
    if (!time) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!SystemTimeToFileTime(time,&value)) return FALSE;
    /* The guest token has no SeSystemtimePrivilege. */
    SetLastError(ERROR_PRIVILEGE_NOT_HELD);
    return FALSE;
}

HRESULT WINAPI CopyFile2(LPCWSTR source,LPCWSTR destination,COPYFILE2_EXTENDED_PARAMETERS *params)
{
    if (params && params->dwSize!=sizeof(*params)) return E_INVALIDARG;
    if (params && ((params->dwCopyFlags & ~COPY_FILE_FAIL_IF_EXISTS) ||
        params->pProgressRoutine)) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    return copy_guest_file(source,destination,params && (params->dwCopyFlags & COPY_FILE_FAIL_IF_EXISTS),
                           TRUE,NULL,NULL,params ? params->pfCancel : NULL)
        ? S_OK : HRESULT_FROM_WIN32(GetLastError());
}

/* Guest filesystem entries have no alternate DOS name. Like Wine's
 * kernelbase/file.c when cAlternateFileName is empty, preserve each
 * component verbatim. Validate the whole path in one provider request. */
static DWORD copy_existing_path(LPCWSTR path,LPWSTR output,DWORD capacity)
{
    if (!path || (!output && capacity)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    DWORD length=0;
    for (;path[length];++length) {
        if (path[length]==L'*' || path[length]==L'?') { SetLastError(ERROR_INVALID_NAME); return 0; }
        if (length>=MAX_PATH-1) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return 0; }
    }
    if (GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES) return 0;
    if (capacity<=length) return length+1;
    for (DWORD i=0;i<=length;i++) output[i]=path[i];
    return length;
}

DWORD WINAPI GetLongPathNameW(LPCWSTR path,LPWSTR output,DWORD capacity)
{
    return copy_existing_path(path,output,capacity);
}

DWORD WINAPI GetShortPathNameW(LPCWSTR path,LPWSTR output,DWORD capacity)
{
    if (path && !*path) { SetLastError(ERROR_BAD_PATHNAME); return 0; }
    return copy_existing_path(path,output,capacity);
}

__declspec(dllimport) NTSTATUS WINAPI NtQueryInformationFile(HANDLE,void *,void *,ULONG,ULONG);
__declspec(dllimport) NTSTATUS WINAPI NtSetInformationFile(HANDLE,void *,void *,ULONG,ULONG);
enum { guest_file_basic_information=4, guest_file_standard_information=5, guest_file_end_of_file_information=20 };

#include "kernelbase-final-path.h"

BOOL WINAPI GetFileInformationByHandleEx(HANDLE file,FILE_INFO_BY_HANDLE_CLASS kind,void *output,DWORD size)
{
    DWORD required;
    switch (kind) {
    case FileBasicInfo: required=sizeof(FILE_BASIC_INFO); break;
    case FileNameInfo: required=sizeof(FILE_NAME_INFO); break;
    case FileAttributeTagInfo: required=sizeof(FILE_ATTRIBUTE_TAG_INFO); break;
    case FileIdInfo: required=sizeof(FILE_ID_INFO); break;
    case FileStandardInfo: required=sizeof(FILE_STANDARD_INFO); break;
    default: SetLastError(ERROR_NOT_SUPPORTED); return FALSE;
    }
    if (!output || size<required) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (kind==FileStandardInfo || kind==FileBasicInfo || kind==FileNameInfo) {
        ULONG_PTR io[2];
        const NTSTATUS status=NtQueryInformationFile(file,io,output,size,
            kind==FileNameInfo ? 9 : kind==FileBasicInfo ? guest_file_basic_information : guest_file_standard_information);
        if (status<0) SetLastError(RtlNtStatusToDosErrorNoTeb(status));
        return status>=0;
    }
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(file,&info)) return FALSE;
    if (kind==FileAttributeTagInfo) {
        FILE_ATTRIBUTE_TAG_INFO *tag=output;
        tag->FileAttributes=info.dwFileAttributes;
        tag->ReparseTag=0; /* The provider exposes ordinary files only. */
    } else {
        FILE_ID_INFO *id=output;
        id->VolumeSerialNumber=info.dwVolumeSerialNumber;
        const ULONGLONG index=(ULONGLONG)info.nFileIndexHigh<<32|info.nFileIndexLow;
        for (unsigned i=0;i<sizeof(id->FileId.Identifier);++i)
            id->FileId.Identifier[i]=i<8 ? index>>(i*8) : 0;
    }
    return TRUE;
}

BOOL WINAPI GetFileSizeEx(HANDLE file,LARGE_INTEGER *size)
{
    if (!size) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    FILE_STANDARD_INFO info;
    if (!GetFileInformationByHandleEx(file,FileStandardInfo,&info,sizeof(info))) return FALSE;
    *size=info.EndOfFile;
    return TRUE;
}

BOOL WINAPI SetFileInformationByHandle(HANDLE file,FILE_INFO_BY_HANDLE_CLASS kind,void *info,DWORD size)
{
    if (kind!=FileEndOfFileInfo) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    if (!info || size<sizeof(FILE_END_OF_FILE_INFO)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    ULONG_PTR io[2];
    const NTSTATUS status=NtSetInformationFile(file,io,info,size,guest_file_end_of_file_information);
    if (status<0) SetLastError(RtlNtStatusToDosErrorNoTeb(status));
    return status>=0;
}

BOOL WINAPI Beep(DWORD frequency,DWORD duration)
{
    if (frequency<37 || frequency>32767) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!duration) return TRUE;
    if (!GuiRequest((HWND)(ULONG_PTR)frequency,GUI_MESSAGE_BEEP,duration,NULL)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    SleepEx(duration,FALSE);
    GuiRequest((HWND)(ULONG_PTR)frequency,GUI_MESSAGE_BEEP,0,NULL);
    return TRUE;
}

/* Wine's finite Sleep uses an NT relative delay. Waiting on the live current
 * thread reaches that same scheduler deadline without consuming a CPU. */
DWORD WINAPI SleepEx(DWORD timeout,BOOL alertable)
{
    DWORD error=GetLastError();
    DWORD result=WaitForSingleObjectEx(GetCurrentThread(),timeout,alertable);
    SetLastError(error);
    return result==WAIT_IO_COMPLETION ? WAIT_IO_COMPLETION : 0;
}

void WINAPI Sleep(DWORD timeout)
{
    SleepEx(timeout,FALSE);
}

DWORD WINAPI GetThreadId(HANDLE thread)
{
    if (thread==GetCurrentThread()) return GetCurrentThreadId();
    if ((ULONG_PTR)thread>MAXDWORD) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }
    DWORD id=0;
    NTSTATUS status=GuiRequest((HWND)thread,GUI_THREAD_QUERY_ID,0,(unsigned *)&id);
    if (status<0) SetLastError(RtlNtStatusToDosErrorNoTeb(status));
    return id;
}

__declspec(dllimport) NTSTATUS WINAPI NtGetContextThread(HANDLE,CONTEXT *);
BOOL WINAPI GetThreadContext(HANDLE thread,CONTEXT *context)
{
    NTSTATUS status=NtGetContextThread(thread,context);
    if (status<0) SetLastError(RtlNtStatusToDosErrorNoTeb(status));
    return status>=0;
}

BOOL WINAPI SetThreadContext(HANDLE thread,const CONTEXT *context)
{
    if (!GetThreadId(thread)) return FALSE;
    SetLastError(context ? ERROR_NOT_SUPPORTED : ERROR_NOACCESS);
    return FALSE;
}

HANDLE WINAPI OpenProcess(DWORD access, BOOL inherit, DWORD pid)
{
    struct { DWORD access, inherit, handle; } request={access,inherit,0};
    const NTSTATUS status=GuiRequest(NULL,GUI_OPEN_PROCESS,pid,(unsigned *)&request);
    if (status<0) {
        SetLastError(status==STATUS_INVALID_CID ? ERROR_INVALID_PARAMETER : RtlNtStatusToDosErrorNoTeb(status));
        return NULL;
    }
    return (HANDLE)(ULONG_PTR)request.handle;
}

DWORD WINAPI GetProcessId(HANDLE process)
{
    if (process==GetCurrentProcess()) return GetCurrentProcessId();
    if ((ULONG_PTR)process>MAXDWORD) { SetLastError(ERROR_INVALID_HANDLE); return 0; }
    unsigned info[4];
    const NTSTATUS status=GuiRequest(NULL,GUI_PROCESS_QUERY_ID,(ULONG_PTR)process,info);
    if (status<0) { SetLastError(RtlNtStatusToDosErrorNoTeb(status)); return 0; }
    return info[0];
}

BOOL WINAPI IsWow64Process2(HANDLE process,USHORT *machine,USHORT *native_machine)
{
    if ((ULONG_PTR)process>MAXDWORD && process!=GetCurrentProcess()) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    union { unsigned packet; USHORT machine[2]; } query;
    NTSTATUS status=GuiRequest((HWND)process,GUI_QUERY_PROCESS_MACHINE,0,&query.packet);
    if (status) {
        SetLastError(RtlNtStatusToDosErrorNoTeb(status));
        return FALSE;
    }
    if (machine) *machine=query.machine[0];
    if (native_machine) *native_machine=query.machine[1];
    return TRUE;
}

BOOL WINAPI IsWow64Process(HANDLE process,BOOL *wow64)
{
    USHORT machine;
    if (!IsWow64Process2(process,&machine,NULL)) return FALSE;
    *wow64=machine!=IMAGE_FILE_MACHINE_UNKNOWN;
    return TRUE;
}

/* A native AMD64 thread has no WoW64 filesystem redirection state.
 * Windows leaves the output cookie alone and reports ERROR_INVALID_FUNCTION. */
BOOL WINAPI Wow64DisableWow64FsRedirection(void **old_value)
{
    SetLastError(ERROR_INVALID_FUNCTION);
    return FALSE;
}

BOOL WINAPI Wow64RevertWow64FsRedirection(void *old_value)
{
    SetLastError(ERROR_INVALID_FUNCTION);
    return FALSE;
}

SIZE_T WINAPI VirtualQuery(LPCVOID address, MEMORY_BASIC_INFORMATION *info, SIZE_T size)
{
    const NTSTATUS status=GuiRequest((HWND)address,GUI_VIRTUAL_QUERY,
        (DWORD)min(size,sizeof(*info)),(unsigned *)info);
    if (status<0) {
        SetLastError(RtlNtStatusToDosErrorNoTeb(status));
        return 0;
    }
    return sizeof(*info);
}

SIZE_T WINAPI VirtualQueryEx(HANDLE process,LPCVOID address,MEMORY_BASIC_INFORMATION *info,SIZE_T size)
{
    if (process!=GetCurrentProcess()) {
        DWORD id=GetProcessId(process);
        if (!id) return 0;
        if (id!=GetCurrentProcessId()) {
            ULONG_PTR args[]={(ULONG_PTR)address,(ULONG_PTR)info,size};
            NTSTATUS status=GuiRequest((HWND)process,GUI_PROCESS_MEMORY,CHILD_QUERY,(unsigned *)args);
            if (status<0) { SetLastError(RtlNtStatusToDosErrorNoTeb(status)); return 0; }
            return sizeof(*info);
        }
    }
    return VirtualQuery(address,info,size);
}

BOOL WINAPI GetDiskFreeSpaceExW(LPCWSTR name,PULARGE_INTEGER available,PULARGE_INTEGER total,
                                PULARGE_INTEGER free_bytes)
{
    WCHAR absolute[MAX_PATH];
    /* Wine open_device_root uses the current drive root for a NULL name. */
    if (name && !*name) { SetLastError(ERROR_PATH_NOT_FOUND); return FALSE; }
    LPCWSTR path=file_operation_path(name ? name : L"\\",absolute,NULL);
    if (!path) return FALSE;
    struct { const WCHAR *path; ULONGLONG available,total,free_bytes; } query={path,0,0,0};
    DWORD status=GuiRequest(NULL,GUI_DISK_SPACE,0,(unsigned *)&query);
    if (status) { SetLastError(status); return FALSE; }
    if (available) available->QuadPart=query.available;
    if (total) total->QuadPart=query.total;
    if (free_bytes) free_bytes->QuadPart=query.free_bytes;
    return TRUE;
}

static DWORD query_file_attributes(LPCWSTR name, WIN32_FILE_ATTRIBUTE_DATA *info)
{
    if (!name || !*name) { SetLastError(ERROR_PATH_NOT_FOUND); return INVALID_FILE_ATTRIBUTES; }
    WCHAR absolute[MAX_PATH];
    LPCWSTR path=file_operation_path(name,absolute,NULL);
    if (!path) return INVALID_FILE_ATTRIBUTES;
    struct { const WCHAR *path; WIN32_FILE_ATTRIBUTE_DATA *out; } query={path,info};
    HRESULT attributes=(HRESULT)GuiRequest(NULL,GUI_SHELL_STAT,info ? 5 : 4,
                                            info ? (unsigned *)&query : (unsigned *)path);
    if (FAILED(attributes)) {
        SetLastError(HRESULT_FACILITY(attributes)==FACILITY_WIN32 ? HRESULT_CODE(attributes) : ERROR_NOT_SUPPORTED);
        return INVALID_FILE_ATTRIBUTES;
    }
    return (DWORD)attributes;
}
DWORD WINAPI GetFileAttributesW(LPCWSTR name)
{
    return query_file_attributes(name, NULL);
}
BOOL WINAPI GetFileAttributesExW(LPCWSTR name, GET_FILEEX_INFO_LEVELS level, void *out)
{
    if (level!=GetFileExInfoStandard || !out) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return query_file_attributes(name, out)!=INVALID_FILE_ATTRIBUTES;
}

BOOL WINAPI SetFileAttributesW(LPCWSTR name,DWORD attributes)
{
    if (!name || !*name) { SetLastError(ERROR_PATH_NOT_FOUND); return FALSE; }
    WCHAR absolute[MAX_PATH];
    LPCWSTR path=file_operation_path(name,absolute,NULL);
    if (!path) return FALSE;
    struct { DWORD attributes; const WCHAR *path; } query={attributes,path};
    DWORD status=GuiRequest(NULL,GUI_FILE_SET_METADATA,1,(unsigned *)&query);
    if (status) SetLastError(status);
    return !status;
}

/* Wine packs the non-null FILETIME arguments into FileBasicInformation. */
BOOL WINAPI SetFileTime(HANDLE file,const FILETIME *creation,const FILETIME *access,const FILETIME *write)
{
    if ((ULONG_PTR)file>MAXDWORD) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    struct { DWORD handle; ULONGLONG times[3]; } query={(DWORD)(ULONG_PTR)file,{0}};
    const FILETIME *times[]={creation,access,write};
    for (unsigned i=0;i<3;++i)
        if (times[i]) query.times[i]=((ULONGLONG)times[i]->dwHighDateTime<<32)|times[i]->dwLowDateTime;
    DWORD status=GuiRequest(NULL,GUI_FILE_SET_METADATA,2,(unsigned *)&query);
    if (status) SetLastError(status);
    return !status;
}

/* The virtual desktop has no independent suspend clock. Both interrupt
 * times use the same monotonic origin as GetTickCount64, in 100 ns units. */
void WINAPI QueryInterruptTimePrecise(ULONGLONG *time)
{
    if (!GuiRequest(NULL,GUI_PRECISE_SYSTEM_TIME,1,(unsigned *)time))
        *time=ExecuteGuestGetTickCount64()*10000;
}

void WINAPI QueryUnbiasedInterruptTimePrecise(ULONGLONG *time)
{
    QueryInterruptTimePrecise(time);
}

void WINAPI GetSystemTimePreciseAsFileTime(FILETIME *time)
{
    ULONGLONG ticks;
    if (!GuiRequest(NULL,GUI_PRECISE_SYSTEM_TIME,0,(unsigned *)&ticks)) {
        GetSystemTimeAsFileTime(time);
        return;
    }
    time->dwLowDateTime=(DWORD)ticks;
    time->dwHighDateTime=(DWORD)(ticks>>32);
}
static size_t wide_length(const WCHAR *s) { const WCHAR *p=s; while (*p) ++p; return p-s; }
static LONG copy_package_string(const WCHAR *name,UINT32 *length,WCHAR *output)
{
    UINT32 required=wide_length(name)+1;
    UINT32 capacity=*length;
    if (capacity<required) {
        *length=required;
        return ERROR_INSUFFICIENT_BUFFER;
    }
    if (!output) return ERROR_INVALID_PARAMETER;
    *length=required;
    for (UINT32 i=0;i<required;++i) output[i]=name[i];
    return ERROR_SUCCESS;
}

static LONG current_package_name(UINT operation,UINT32 *length,WCHAR *output)
{
    if (!length) return ERROR_INVALID_PARAMETER;
    WCHAR name[MAX_PATH];
    LONG status=GuiRequest(NULL,GUI_SHELL_PACKAGE_FOLDER,operation,(unsigned *)name);
    return status ? status : copy_package_string(name,length,output);
}

LONG WINAPI GetCurrentPackageFullName(UINT32 *length,WCHAR *output)
{
    return current_package_name(2,length,output);
}

LONG WINAPI GetCurrentApplicationUserModelId(UINT32 *length,WCHAR *output)
{
    return current_package_name(3,length,output);
}

LONG WINAPI GetPackagePathByFullName(PCWSTR full_name,UINT32 *length,WCHAR *output)
{
    if (!full_name || !length) return ERROR_INVALID_PARAMETER;
    WCHAR path[MAX_PATH];
    unsigned count=0;
    while (count<ARRAY_SIZE(path)-1 && full_name[count]) {
        path[count]=full_name[count];
        ++count;
    }
    if (full_name[count]) return ERROR_INVALID_PARAMETER;
    path[count]=0;
    LONG status=GuiRequest(NULL,GUI_SHELL_PACKAGE_FOLDER,4,(unsigned *)path);
    return status ? status : copy_package_string(path,length,output);
}

LONG WINAPI GetCurrentPackagePath(UINT32 *length,WCHAR *output)
{
    return current_package_name(5,length,output);
}

/* The launch catalog contains installed, immutable packages. Their
 * effective directory is the installation directory. */
#ifndef APPMODEL_ERROR_NO_MUTABLE_DIRECTORY
#define APPMODEL_ERROR_NO_MUTABLE_DIRECTORY 15707L
#endif
LONG WINAPI GetCurrentPackagePath2(UINT32 type,UINT32 *length,WCHAR *output)
{
    if (!length || (*length && !output) || type>5) return ERROR_INVALID_PARAMETER;
    if (type==0 || type==2) return GetCurrentPackagePath(length,output);
    UINT32 required=0;
    LONG status=GetCurrentPackagePath(&required,NULL);
    if (status!=ERROR_INSUFFICIENT_BUFFER) return status;
    return type==1 ? APPMODEL_ERROR_NO_MUTABLE_DIRECTORY : ERROR_NOT_FOUND;
}

LONG WINAPI GetPackagePathByFullName2(PCWSTR full_name,UINT32 type,UINT32 *length,WCHAR *output)
{
    if (!length || (*length && !output) || type>5) return ERROR_INVALID_PARAMETER;
    if (type==0 || type==2) return GetPackagePathByFullName(full_name,length,output);
    UINT32 required=0;
    LONG status=GetPackagePathByFullName(full_name,&required,NULL);
    if (status!=ERROR_INSUFFICIENT_BUFFER) return status;
    return type==1 ? APPMODEL_ERROR_NO_MUTABLE_DIRECTORY : ERROR_NOT_FOUND;
}

HRESULT WINAPI IsMrtResourceRedirectionEnabled(PCWSTR package,BOOL *enabled)
{
    if (!enabled) return E_POINTER;
    /* The guest resolves PRI files in the installed package graph and
     * has no per-package MRT redirection overrides. */
    *enabled=FALSE;
    return S_OK;
}

static BOOL package_ascii_alphanumeric(WCHAR ch)
{
    ch=full_path_ascii_lower(ch);
    return (ch>=L'a' && ch<=L'z') || (ch>=L'0' && ch<=L'9');
}

#include "kernelbase-package.h"

LONG WINAPI ParseApplicationUserModelId(const WCHAR *app,UINT32 *family_length,WCHAR *family,
                                       UINT32 *relative_length,WCHAR *relative)
{
    if (!app || !family_length || !relative_length ||
        (*family_length && !family) || (*relative_length && !relative)) return ERROR_INVALID_PARAMETER;
    unsigned name=0;
    while (app[name] && app[name]!=L'_') {
        if (name==50 || (!package_ascii_alphanumeric(app[name]) && app[name]!=L'.' && app[name]!=L'-'))
            return ERROR_INVALID_PARAMETER;
        ++name;
    }
    if (name<3 || app[name]!=L'_' || app[name-1]==L'.' || full_path_legacy_device(app,name))
        return ERROR_INVALID_PARAMETER;
    for (unsigned i=name+1;i<name+14;++i) {
        WCHAR ch=full_path_ascii_lower(app[i]);
        if (!package_ascii_alphanumeric(ch) || ch==L'i' || ch==L'l' || ch==L'o' || ch==L'u')
            return ERROR_INVALID_PARAMETER;
    }
    unsigned family_chars=name+14;
    if (app[family_chars]!=L'!') return ERROR_INVALID_PARAMETER;
    const WCHAR *app_id=app+family_chars+1;
    unsigned relative_chars=0;
    while (app_id[relative_chars]) {
        if (relative_chars==64 || (!package_ascii_alphanumeric(app_id[relative_chars]) &&
                                   app_id[relative_chars]!=L'.')) return ERROR_INVALID_PARAMETER;
        ++relative_chars;
    }
    if (!relative_chars) return ERROR_INVALID_PARAMETER;
    BOOL fits=*family_length>family_chars && *relative_length>relative_chars;
    *family_length=family_chars+1;
    *relative_length=relative_chars+1;
    if (!fits) return ERROR_INSUFFICIENT_BUFFER;
    for (unsigned i=0;i<family_chars;++i) family[i]=app[i];
    family[family_chars]=0;
    for (unsigned i=0;i<=relative_chars;++i) relative[i]=app_id[i];
    return ERROR_SUCCESS;
}
static int wide_compare(const WCHAR *a,const WCHAR *b,size_t n)
{
    for (size_t i=0;i<n;++i) {
        if (a[i]!=b[i]) return (int)a[i]-(int)b[i];
        if (!a[i]) break;
    }
    return 0;
}
#define wcslen wide_length
#define wcsncmp wide_compare
static ULONG get_resource_lcids(LANGID *list,ULONG count,LANGID lang)
{
    list[0]=lang;
    list[1]=MAKELANGID(PRIMARYLANGID(lang),SUBLANG_NEUTRAL);
    list[2]=RESOURCE_LANG;
    return lang ? 2 : 3;
}
static HMODULE main_image(void) { return *(HMODULE *)((BYTE *)RtlGetCurrentPeb()+0x10); }
#define GetModuleHandleW(unused) main_image()
static IMAGE_NT_HEADERS *RtlImageNtHeader(HMODULE mod)
{
    IMAGE_DOS_HEADER *dos=(void *)mod;
    if (!dos || dos->e_magic!=IMAGE_DOS_SIGNATURE) return NULL;
    IMAGE_NT_HEADERS *nt=(void *)((BYTE *)mod+dos->e_lfanew);
    return nt->Signature==IMAGE_NT_SIGNATURE ? nt : NULL;
}
static NTSTATUS mui_access_resource(HMODULE,const IMAGE_RESOURCE_DATA_ENTRY *,void **,ULONG *);
static NTSTATUS LdrAccessResource(HMODULE module,const IMAGE_RESOURCE_DATA_ENTRY *entry,void **data,ULONG *size)
{
    if (!entry || !module) return STATUS_RESOURCE_DATA_NOT_FOUND;
    NTSTATUS satellite=mui_access_resource(module,entry,data,size);
    if (satellite!=STATUS_NOT_FOUND) return satellite;
    if (data) *data=(BYTE *)module+entry->OffsetToData;
    if (size) *size=entry->Size;
    return STATUS_SUCCESS;
}
static BOOL set_ntstatus(NTSTATUS status)
{
    if (status) resource_error(RtlNtStatusToDosErrorNoTeb(status));
    return !status;
}

#include "kernelbase-thread-information.h"

EXECUTION_STATE WINAPI SetThreadExecutionState(EXECUTION_STATE flags)
{
    unsigned previous;
    if (!flags) return set_ntstatus(STATUS_INVALID_PARAMETER);
    if (!set_ntstatus(GuiRequest(NULL,GUI_EXECUTION_STATE,flags,&previous))) return 0;
    return previous;
}

static BOOL process_power_information(HANDLE process,PROCESS_INFORMATION_CLASS type,void *buffer,DWORD size,BOOL set)
{
    if (type!=ProcessPowerThrottling) return set_ntstatus(STATUS_NOT_SUPPORTED);
    if (!buffer || size!=sizeof(PROCESS_POWER_THROTTLING_STATE)) return set_ntstatus(STATUS_INVALID_PARAMETER);
    if (process!=GetCurrentProcess() && (ULONG_PTR)process>MAXDWORD) return set_ntstatus(STATUS_INVALID_HANDLE);
    PROCESS_POWER_THROTTLING_STATE *state=buffer;
    unsigned data=0;
    if (set) {
        if (state->Version!=1 || (state->ControlMask&~5u) || (state->StateMask&~state->ControlMask))
            return set_ntstatus(STATUS_INVALID_PARAMETER);
        data=0x10000|state->ControlMask|(state->StateMask<<8);
    }
    NTSTATUS status=GuiRequest((HWND)process,GUI_PROCESS_POWER,data,&data);
    if (!status && !set) *state=(PROCESS_POWER_THROTTLING_STATE){1,data&5,(data>>8)&5};
    return set_ntstatus(status);
}

BOOL WINAPI GetProcessInformation(HANDLE process,PROCESS_INFORMATION_CLASS type,void *buffer,DWORD size)
{
    return process_power_information(process,type,buffer,size,FALSE);
}

BOOL WINAPI SetProcessInformation(HANDLE process,PROCESS_INFORMATION_CLASS type,void *buffer,DWORD size)
{
    return process_power_information(process,type,buffer,size,TRUE);
}

static NTSTATUS thread_handle_request(HANDLE handle, DWORD operation, DWORD argument, DWORD *result)
{
    if ((ULONG_PTR)handle>MAXDWORD && handle!=GetCurrentThread() && handle!=GetCurrentProcess())
        return STATUS_INVALID_HANDLE;
    unsigned request[2]={operation,0};
    NTSTATUS status=GuiRequest((HWND)handle,GUI_THREAD_HANDLE,argument,request);
    if (!status && result) *result=request[1];
    return status;
}

HANDLE WINAPI OpenThread(DWORD access, BOOL inherit, DWORD id)
{
    DWORD handle=0;
    NTSTATUS status=thread_handle_request((HANDLE)(ULONG_PTR)id,
        inherit ? RPC_OPEN_INHERITABLE_THREAD : RPC_OPEN_THREAD,access,&handle);
    if (status==STATUS_INVALID_CID) SetLastError(ERROR_INVALID_PARAMETER);
    else set_ntstatus(status);
    return (HANDLE)(ULONG_PTR)handle;
}

INT WINAPI GetThreadPriority(HANDLE thread)
{
    DWORD priority;
    if (!set_ntstatus(thread_handle_request(thread,RPC_GET_THREAD_PRIORITY,0,&priority)))
        return THREAD_PRIORITY_ERROR_RETURN;
    return (INT)priority;
}

BOOL WINAPI SetThreadPriority(HANDLE thread, INT priority)
{
    return set_ntstatus(thread_handle_request(thread,RPC_SET_THREAD_PRIORITY,priority,NULL));
}

BOOL WINAPI SetHandleInformation(HANDLE file,DWORD mask,DWORD flags)
{
    if (is_pipe_handle(file)) {
        DWORD args[]={HandleToULong(file),mask,flags};
        return pipe_operation(1,args);
    }
    mask&=HANDLE_FLAG_INHERIT|HANDLE_FLAG_PROTECT_FROM_CLOSE;
    return set_ntstatus(thread_handle_request(file,RPC_GET_HANDLE_FLAGS,MAKELONG(mask,flags&mask),NULL));
}

BOOL WINAPI GetHandleInformation(HANDLE handle, DWORD *flags)
{
    if (is_pipe_handle(handle)) {
        if (!flags) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
        DWORD args[]={HandleToULong(handle),0,0};
        if (!pipe_operation(1,args)) return FALSE;
        *flags=args[0];
        return TRUE;
    }
    return set_ntstatus(thread_handle_request(handle,RPC_GET_HANDLE_FLAGS,0,flags));
}

HANDLE WINAPI CreateWaitableTimerExW(SECURITY_ATTRIBUTES *security, LPCWSTR name,DWORD flags,DWORD access)
{
    /* The guest broker supports ordinary waitable timers and its default
     * object namespace. A custom DACL or requested high-resolution clock
     * needs facilities outside that scope. */
    const DWORD valid_flags=CREATE_WAITABLE_TIMER_MANUAL_RESET|CREATE_WAITABLE_TIMER_HIGH_RESOLUTION;
    if (flags & ~valid_flags) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    if ((flags & CREATE_WAITABLE_TIMER_HIGH_RESOLUTION) || (security && security->lpSecurityDescriptor)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    struct { LPCWSTR name; DWORD access,inherit,manual,handle; } request={
        name,access,security && security->bInheritHandle,
        flags & CREATE_WAITABLE_TIMER_MANUAL_RESET,0
    };
    NTSTATUS status=GuiRequest(NULL,GUI_WAITABLE_TIMER,WAITABLE_TIMER_CREATE,(unsigned *)&request);
    SetLastError(status==STATUS_OBJECT_NAME_EXISTS ? ERROR_ALREADY_EXISTS : RtlNtStatusToDosErrorNoTeb(status));
    return (HANDLE)(ULONG_PTR)request.handle;
}

/* Wine kernelbase/sync.c defaults the legacy API to full timer access. */
HANDLE WINAPI CreateWaitableTimerW(SECURITY_ATTRIBUTES *security,BOOL manual,LPCWSTR name)
{
    return CreateWaitableTimerExW(security,name,manual ? CREATE_WAITABLE_TIMER_MANUAL_RESET : 0,
                                  TIMER_ALL_ACCESS);
}

BOOL WINAPI SetWaitableTimer(HANDLE handle,const LARGE_INTEGER *due,LONG period,
                            PTIMERAPCROUTINE callback,LPVOID argument,BOOL resume)
{
    if ((ULONG_PTR)handle>MAXDWORD) return set_ntstatus(STATUS_INVALID_HANDLE);
    if (!due || period<0) return set_ntstatus(STATUS_INVALID_PARAMETER);
    if (callback) return set_ntstatus(STATUS_NOT_SUPPORTED);
    struct { LONGLONG due; LONG period; } request={due->QuadPart,period};
    NTSTATUS status=GuiRequest((HWND)handle,GUI_WAITABLE_TIMER,WAITABLE_TIMER_SET,(unsigned *)&request);
    if (!status && resume) SetLastError(ERROR_NOT_SUPPORTED);
    return set_ntstatus(status);
}

BOOL WINAPI CancelWaitableTimer(HANDLE handle)
{
    if ((ULONG_PTR)handle>MAXDWORD) return set_ntstatus(STATUS_INVALID_HANDLE);
    return set_ntstatus(GuiRequest((HWND)handle,GUI_WAITABLE_TIMER,WAITABLE_TIMER_CANCEL,NULL));
}

BOOL WINAPI SwitchToThread(void)
{
    /* Sleep(0) reaches the real broker checkpoint. The browser cannot
     * report a discrete scheduler handoff between its concurrent workers. */
    Sleep(0);
    return FALSE;
}

void WINAPI RaiseFailFastException(EXCEPTION_RECORD *record,CONTEXT *context,DWORD flags)
{
    const DWORD status=record ? record->ExceptionCode : STATUS_FAIL_FAST_EXCEPTION;
    if (record && (flags & FAIL_FAST_GENERATE_EXCEPTION_ADDRESS))
        record->ExceptionAddress=__builtin_return_address(0);
    /* Wine bypasses guest exception handlers by terminating the process.
     * There is no guest debugger or system error reporting service. */
    TerminateProcess(GetCurrentProcess(),status);
    ExitProcess(status);
}

void WINAPI TerminateProcessOnMemoryExhaustion(SIZE_T allocation_size)
{
    EXCEPTION_RECORD record;
    /* The guest has no system commit, job, or memory-tier accounting.
     * Preserve the requested size and leave unavailable fields zero. */
    record.ExceptionCode=0xc00001ad; /* STATUS_FATAL_MEMORY_EXHAUSTION */
    record.ExceptionFlags=0;
    record.ExceptionRecord=NULL;
    record.ExceptionAddress=__builtin_return_address(0);
    record.NumberParameters=5;
    record.ExceptionInformation[0]=allocation_size;
    for (unsigned i=1;i<EXCEPTION_MAXIMUM_PARAMETERS;i++) record.ExceptionInformation[i]=0;
    RaiseFailFastException(&record,NULL,0);
}

BOOL WINAPI ExecuteGuestSetEnvironmentVariableW(LPCWSTR,LPCWSTR);
BOOL WINAPI SetEnvironmentVariableW(LPCWSTR name,LPCWSTR value)
{
    /* Pinned Wine handles validation, both TEB error slots, and updates
     * the guest-owned PEB environment under its real process lock. */
    return ExecuteGuestSetEnvironmentVariableW(name,value);
}
NTSTATUS WINAPI ExecuteGuestInitializeCriticalSectionEx(CRITICAL_SECTION *,DWORD,DWORD);
BOOL WINAPI InitializeCriticalSectionEx(CRITICAL_SECTION *section,DWORD spin,DWORD flags)
{
    /* The ordinary guest provider reports unsupported scoped flags, rather
     * than using Wine's general RtlRaiseStatus path (not available here). */
    return set_ntstatus(ExecuteGuestInitializeCriticalSectionEx(section,spin,flags));
}
BOOL WINAPI InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION *section,DWORD spin)
{
    /* Use the guest's no-debug profile: pinned Wine handles the high bit
     * and guest processor count. Zero does not request Windows' adaptive
     * native tuning, and does not depend on a guest OS-version profile. */
    return set_ntstatus(ExecuteGuestInitializeCriticalSectionEx(section,spin,0));
}
/* Like Wine's Win32 heap wrapper, translate failure into both TEB slots.
 * Avoid changing other compact KernelBase NTSTATUS adapters. */
__declspec(dllimport) NTSTATUS WINAPI RtlQueryHeapInformation(HANDLE, HEAP_INFORMATION_CLASS, void *, SIZE_T, SIZE_T *);
__declspec(dllimport) void WINAPI RtlSetLastWin32ErrorAndNtStatusFromNtStatus(NTSTATUS);
static BOOL set_heap_ntstatus(NTSTATUS status)
{
    if (status) RtlSetLastWin32ErrorAndNtStatusFromNtStatus(status);
    return !status;
}
BOOL WINAPI HeapQueryInformation(HANDLE heap, HEAP_INFORMATION_CLASS type, void *out, SIZE_T bytes, SIZE_T *written)
{
    return set_heap_ntstatus(RtlQueryHeapInformation(heap, type, out, bytes, written));
}
#include "../ntdll/heap-compact-protocol.h"
SIZE_T WINAPI HeapCompact(HANDLE heap, DWORD flags)
{
    struct execute_compact_probe compact = { flags, 0, 0 };
    NTSTATUS status = RtlQueryHeapInformation(heap, EXECUTE_HEAP_COMPACT_CLASS, &compact, sizeof(compact), NULL);
    if (!set_heap_ntstatus(status)) return 0;
    /* Microsoft specifies NO_ERROR for the valid no-free-space result. */
    if (!compact.largest) SetLastError(ERROR_SUCCESS);
    return compact.largest;
}
/* Counted AMD64 LdrLoadDll ABI. Keeping Length separate allows trimming
 * without copying. Restricted searches retain their policy in the loader. */
struct execute_loader_name { USHORT length, capacity; const WCHAR *buffer; };
_Static_assert(sizeof(struct execute_loader_name) == 16, "AMD64 UNICODE_STRING");
__declspec(dllimport) NTSTATUS WINAPI LdrLoadDll(const WCHAR *, ULONG *, const struct execute_loader_name *, HMODULE *);

/* Wine's per-process search list lives with the browser file broker so
 * worker threads see the same directories and cookie lifetimes. */
BOOL WINAPI SetDefaultDllDirectories(DWORD flags)
{
    const DWORD dirs=LOAD_LIBRARY_SEARCH_APPLICATION_DIR|LOAD_LIBRARY_SEARCH_USER_DIRS|
                     LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS;
    if (!flags || (flags&~dirs)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD error=GuiRequest(NULL,GUI_SET_DEFAULT_DLL_DIRECTORIES,flags,NULL);
    if (error) SetLastError(error);
    return !error;
}

DLL_DIRECTORY_COOKIE WINAPI AddDllDirectory(LPCWSTR path)
{
    if (!path || !path[0] || path[1]!=':' || (path[2]!='\\' && path[2]!='/')) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    DWORD attributes=GetFileAttributesW(path);
    if (attributes==INVALID_FILE_ATTRIBUTES) return NULL;
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        SetLastError(ERROR_DIRECTORY);
        return NULL;
    }
    ULONG_PTR packet=(ULONG_PTR)path;
    DWORD error=GuiRequest(NULL,GUI_DLL_DIRECTORY,0,(unsigned *)&packet);
    if (error) SetLastError(error);
    return error ? NULL : (DLL_DIRECTORY_COOKIE)packet;
}

BOOL WINAPI RemoveDllDirectory(DLL_DIRECTORY_COOKIE cookie)
{
    ULONG_PTR id=(ULONG_PTR)cookie;
    DWORD error=!id || id>MAXDWORD ? ERROR_INVALID_PARAMETER :
        GuiRequest(NULL,GUI_DLL_DIRECTORY,(DWORD)id,NULL);
    if (error) SetLastError(error);
    return !error;
}

HMODULE WINAPI LoadLibraryExW(LPCWSTR name, HANDLE reserved, DWORD flags)
{
    if (!name || reserved)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    /* LOAD_LIBRARY_SEARCH_SYSTEM32_NO_FORWARDER. The guest loader
     * resolves API-set names against its schema before entering the
     * system scope and does not search a separate forwarders directory. */
    if (flags==0x4000) flags=LOAD_LIBRARY_SEARCH_SYSTEM32;
    const DWORD data_flags=LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_AS_IMAGE_RESOURCE;
    BOOL resources=(flags&data_flags) &&
        !(flags&~(data_flags|LOAD_WITH_ALTERED_SEARCH_PATH|LOAD_LIBRARY_SEARCH_SYSTEM32));
    const DWORD search_dirs=LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_APPLICATION_DIR|
        LOAD_LIBRARY_SEARCH_USER_DIRS|LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS;
    if ((flags&search_dirs) && (flags&LOAD_WITH_ALTERED_SEARCH_PATH)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (!resources && flags != LOAD_WITH_ALTERED_SEARCH_PATH && (flags&~search_dirs))
    {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    unsigned length = 0;
    while (length < MAX_PATH && name[length]) ++length;
    if (length == MAX_PATH)
    {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return NULL;
    }
    BOOL extended=extended_drive_path(name);
    if ((flags&LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR) && !extended &&
        (length<4 || name[1]!=':' || (name[2]!='\\' && name[2]!='/') ||
         (unsigned)((name[0]|32)-'a')>25)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    unsigned capacity = length + 1;
    if (flags == LOAD_WITH_ALTERED_SEARCH_PATH && !extended)
    {
        /* A bare name supplies no directory to substitute. Only a fully
         * qualified DOS path can establish an alternate search directory. */
        unsigned i = 0;
        while (i < length && name[i] != L'\\' && name[i] != L'/' && name[i] != L':') ++i;
        if (i == length) flags = 0;
        else if (i != 1 || length < 4 || name[1] != L':' ||
                 (name[2] != L'\\' && name[2] != L'/') ||
                 (unsigned)((name[0] | 32) - L'a') > 25)
        {
            SetLastError(ERROR_NOT_SUPPORTED);
            return NULL;
        }
    }
    while (length && name[length-1] == L' ') --length;
    if (!length)
    {
        RtlSetLastWin32ErrorAndNtStatusFromNtStatus(STATUS_DLL_NOT_FOUND);
        return NULL;
    }
    if (resources) {
        WCHAR trimmed[MAX_PATH];
        unsigned start=0;
        if ((flags&LOAD_LIBRARY_SEARCH_SYSTEM32) && !extended &&
            !(length>2 && name[1]==':' && (name[2]=='\\' || name[2]=='/'))) {
            static const WCHAR system_dir[]=L"C:\\Windows\\System32\\";
            for (unsigned i=0;i<length;i++)
                if (name[i]=='\\' || name[i]=='/' || name[i]==':') {
                    SetLastError(ERROR_INVALID_PARAMETER);
                    return NULL;
                }
            start=ARRAY_SIZE(system_dir)-1;
            if (start+length>=MAX_PATH) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return NULL; }
            for (unsigned i=0;i<start;i++) trimmed[i]=system_dir[i];
        }
        for (unsigned i=0;i<length;i++) trimmed[start+i]=name[i];
        trimmed[start+length]=0;
        return load_datafile(trimmed,flags&LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    }
    const struct execute_loader_name counted = {
        length * sizeof(*name), capacity * sizeof(*name), name
    };
    ULONG attributes = 0;
    HMODULE handle = NULL;
    /* Wine tags its encoded search flags in the low bit of load_path. */
    NTSTATUS status = LdrLoadDll((const WCHAR *)(ULONG_PTR)(flags | 1), &attributes, &counted, &handle);
    if (status)
    {
        RtlSetLastWin32ErrorAndNtStatusFromNtStatus(status);
        return NULL;
    }
    return handle;
}
INT WINAPI MulDiv(INT a, INT b, INT divisor)
{
    /* AMD64 Win32 handles a zero product before rejecting INT_MIN
     * multiplicands. An INT_MIN divisor itself is valid. No TEB writes. */
    if (!divisor) return -1;
    if (!a || !b) return 0;
    if (a == INT_MIN || b == INT_MIN) return -1;

    LONGLONG numerator = (LONGLONG)a * b;
    LONGLONG denominator = divisor;
    if (denominator < 0)
    {
        numerator = -numerator;
        denominator = -denominator;
    }
    numerator += numerator < 0 ? -(denominator / 2) : denominator / 2;
    LONGLONG result = numerator / denominator;
    if (result < -INT_MAX || result > INT_MAX) return -1;
    return (INT)result;
}
__declspec(dllimport) NTSTATUS WINAPI RtlWalkHeap(HANDLE, void *);
#include "wine-heap-walk.inc"
static NTSTATUS guest_allocate_luid(PLUID luid)
{
    return GuiRequest(NULL,GUI_ALLOCATE_LUID,0,(unsigned *)luid);
}
static ATOM string_atom(unsigned operation,BOOL local,LPCWSTR name)
{
    if ((ULONG_PTR)name<=0xffff) {
        if ((ULONG_PTR)name<MAXINTATOM) return (ATOM)(ULONG_PTR)name;
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    for (unsigned i=0;i<=GUEST_USER_ATOM_NAME_MAX;i++) {
        if (!name[i]) {
            NTSTATUS value=GuiRequest(NULL,operation,local,(unsigned *)name);
            return set_ntstatus(value<0 ? value : 0) ? (ATOM)value : 0;
        }
    }
    SetLastError(ERROR_INVALID_PARAMETER);
    return 0;
}

static ATOM remove_atom(BOOL local,ATOM atom)
{
    if (atom<MAXINTATOM) return 0;
    return set_ntstatus(GuiRequest((HWND)(ULONG_PTR)atom,GUI_DELETE_ATOM,local,NULL)) ? 0 : atom;
}

ATOM WINAPI AddAtomW(LPCWSTR name) { return string_atom(GUI_ADD_ATOM,TRUE,name); }
ATOM WINAPI FindAtomW(LPCWSTR name) { return string_atom(GUI_FIND_ATOM,TRUE,name); }
ATOM WINAPI DeleteAtom(ATOM atom) { return remove_atom(TRUE,atom); }
ATOM WINAPI GlobalAddAtomW(LPCWSTR name) { return string_atom(GUI_ADD_ATOM,FALSE,name); }
static ATOM ansi_string_atom(UINT operation,BOOL local,LPCSTR name)
{
    if ((ULONG_PTR)name<=0xffff) return string_atom(operation,local,(LPCWSTR)name);
    /* ACP can use up to four bytes per UTF-16 code unit. Wine's atom
       table limit applies after conversion, not to the source bytes. */
    enum { max_source=4*GUEST_USER_ATOM_NAME_MAX };
    WCHAR wide[GUEST_USER_ATOM_NAME_MAX+1];
    int length=0;
    while (length<=max_source && name[length]) ++length;
    int chars=length && length<=max_source ?
        MultiByteToWideChar(CP_ACP,0,name,length,wide,GUEST_USER_ATOM_NAME_MAX) : 0;
    if (!chars) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    wide[chars]=0;
    return string_atom(operation,local,wide);
}
ATOM WINAPI GlobalAddAtomA(LPCSTR name) { return ansi_string_atom(GUI_ADD_ATOM,FALSE,name); }
ATOM WINAPI FindAtomA(LPCSTR name) { return ansi_string_atom(GUI_FIND_ATOM,TRUE,name); }
ATOM WINAPI GlobalFindAtomW(LPCWSTR name) { return string_atom(GUI_FIND_ATOM,FALSE,name); }
ATOM WINAPI GlobalDeleteAtom(ATOM atom) { return remove_atom(FALSE,atom); }
#include <unknwn.h>
typedef struct { const IID *piid; DWORD dwOffset; } QITAB;
static const IID guest_unknown_iid={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static BOOL guest_equal_iid(REFIID a,REFIID b)
{
    for (UINT i=0;i<sizeof(IID);i++) if (((const BYTE *)a)[i]!=((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}
#undef IsEqualIID
#define IsEqualIID guest_equal_iid
#define IID_IUnknown guest_unknown_iid
#define IUnknown_AddRef(p) ((p)->lpVtbl->AddRef(p))
#define WARN(...) ((void)0)
#define NtAllocateLocallyUniqueId guest_allocate_luid
#define GetLogicalDriveStringsW wine_drive_strings
#define lstrlenW wide_length
#include "wine-functions.inc"
#undef GetLogicalDriveStringsW
DWORD WINAPI GetLogicalDriveStringsW(DWORD len,WCHAR *buffer)
{
    return wine_drive_strings(len,buffer);
}
#undef lstrlenW
#undef NtAllocateLocallyUniqueId
#undef WARN
#undef IUnknown_AddRef
#undef IID_IUnknown
#undef IsEqualIID
#include "kernelbase-mui.h"

UINT WINAPI GetACP(void) { return ANSI_CP; }
/* All four supported East Asian locales use their ANSI page for OEM as well. */
UINT WINAPI GetOEMCP(void) { return ANSI_CP; }

static const CPTABLEINFO *get_codepage_table(UINT codepage);

/* The compact Wine code page catalog retains the lead-byte ranges in
 * the NLS header instead of duplicating the 256-entry DBCS offset table. */
BOOL WINAPI IsDBCSLeadByteEx(UINT codepage,BYTE byte)
{
    const CPTABLEINFO *info=get_codepage_table(codepage);
    if (!info || info->MaximumCharacterSize!=2) return FALSE;
    for (UINT i=0;i+1<sizeof(info->LeadByte) && info->LeadByte[i];i+=2)
        if (byte>=info->LeadByte[i] && byte<=info->LeadByte[i+1]) return TRUE;
    return FALSE;
}

BOOL WINAPI IsDBCSLeadByte(BYTE byte)
{
    return IsDBCSLeadByteEx(CP_ACP,byte);
}
__declspec(dllimport) NTSTATUS WINAPI RtlUTF8ToUnicodeN(WCHAR *,DWORD,DWORD *,const char *,DWORD);
#include "wine-kernelbase-codepage.inc"

/* Wine kernelbase/locale.c resolves CP_THREAD_ACP from the calling thread,
 * including changes made with SetThreadLocale after the process starts. */
static UINT resolve_codepage(UINT page)
{
    if (page==CP_THREAD_ACP) {
        DWORD ansi=0;
        LCID locale=GetThreadLocale();
        if (locale!=GetSystemDefaultLCID() &&
            GetLocaleInfoW(locale,LOCALE_IDEFAULTANSICODEPAGE|LOCALE_RETURN_NUMBER,
                           (WCHAR *)&ansi,sizeof(ansi)/sizeof(WCHAR)) && ansi) return ansi;
        return GetACP();
    }
    if (page==CP_ACP) return GetACP();
    if (page==CP_OEMCP) return GetOEMCP();
    return page;
}

static const CPTABLEINFO *get_codepage_table(UINT codepage)
{
    static const CPTABLEINFO utf7={.CodePage=CP_UTF7,.MaximumCharacterSize=5,.DefaultChar='?'};
    static const CPTABLEINFO utf8={.CodePage=CP_UTF8,.MaximumCharacterSize=4,.DefaultChar='?'};
    codepage=resolve_codepage(codepage);
    switch (codepage) {
    case CP_MACCP: codepage=10000; break; /* Guest's en-US system locale. */
    case CP_UTF7: return &utf7;
    case CP_UTF8: return &utf8;
    }
    for (unsigned i=0;i<ARRAY_SIZE(codepage_catalog);++i)
        if (codepage_catalog[i].CodePage==codepage) return &codepage_catalog[i];
    return NULL;
}

int WINAPI MultiByteToWideChar(UINT cp,DWORD flags,LPCCH src,int len,LPWSTR dst,int capacity)
{
    cp=resolve_codepage(cp);
    USHORT *table=conversion_table(cp);
    if ((!table && cp!=CP_UTF8) || !src || !len || len < -1 || capacity<0 || (capacity && !dst)) {
        resource_error(ERROR_INVALID_PARAMETER); return 0;
    }
    if (flags & ~(MB_ERR_INVALID_CHARS | (cp==CP_UTF8 ? 0 : MB_PRECOMPOSED|MB_USEGLYPHCHARS))) {
        resource_error(ERROR_INVALID_FLAGS); return 0;
    }
    if (len==-1) { len=1; while (src[len-1]) ++len; }
    if (cp==CP_UTF8) return mbstowcs_utf8(flags,src,len,dst,capacity);
    CPTABLEINFO info;
    init_codepage_table(table,&info);
    /* Wine's mbstowcs_codepage selects the optional glyph table in the
     * code page data only for this conversion, as used by OemToCharW. */
    if ((flags&MB_USEGLYPHCHARS) && info.MultiByteTable[256]==256)
        info.MultiByteTable+=257;
    if ((flags&MB_ERR_INVALID_CHARS) && check_invalid_chars(&info,(const BYTE *)src,len)) {
        resource_error(ERROR_NO_UNICODE_TRANSLATION);
        return 0;
    }
    unsigned need=cp_mbstowcs_size(&info,src,len);
    if (!capacity) return need;
    /* Windows writes the decoded prefix even when only the terminating
     * null does not fit. cp_mbstowcs stops at a character boundary. */
    int written=cp_mbstowcs(&info,dst,capacity,src,len);
    if ((unsigned)capacity<need) { resource_error(ERROR_INSUFFICIENT_BUFFER); return 0; }
    return written;
}
static LPWSTR resource_name(const void *name,BOOL ansi)
{
    if (IS_INTRESOURCE(name)) return (LPWSTR)name;
    int len=ansi ? MultiByteToWideChar(CP_ACP,0,name,-1,NULL,0) : (int)wide_length(name)+1;
    WCHAR *buf=HeapAlloc(GetProcessHeap(),0,len*sizeof(WCHAR));
    if (!buf) return NULL;
    if (ansi) MultiByteToWideChar(CP_ACP,0,name,-1,buf,len);
    else for (int i=0;i<len;++i) buf[i]=((LPCWSTR)name)[i];
    if (buf[0]=='#') {
        unsigned id=0;
        for (int i=1;i<len-1;++i) {
            if (buf[i]<'0' || buf[i]>'9' || (id=id*10+buf[i]-'0')>65535) { id=0; break; }
        }
        HeapFree(GetProcessHeap(),0,buf);
        return MAKEINTRESOURCEW(id);
    }
    for (int i=0;i<len;++i) buf[i]=casemap(upper,buf[i]);
    return buf;
}
#include "kernelbase-resource-enum.h"

static WCHAR expression_char(WCHAR ch,BOOLEAN insensitive,const WCHAR *table)
{
    return !insensitive ? ch : table ? table[ch] : casemap(upper,ch);
}

/* A counted expression and name, with the DOS wildcard rules used by Wine's
 * match_filename_part. Keep possible end offsets in one row: consecutive
 * stars must not recursively revisit the same suffixes on the guest stack. */
BOOLEAN WINAPI execute_RtlIsNameInUnUpcasedExpression(const struct execute_loader_name *expression,
    const struct execute_loader_name *name,BOOLEAN insensitive,const WCHAR *table)
{
    if (!name || !expression || ((name->length|expression->length)&1)) return FALSE;
    const WCHAR *mask=expression->buffer,*text=name->buffer;
    unsigned m=expression->length/sizeof(WCHAR),n=name->length/sizeof(WCHAR);
    if (!m || !n) return m==n;
    if (!mask || !text) return FALSE;
    /* Literal names and initial literal segments are common. */
    while (m && !is_wildcard(*mask)) {
        if (!n || expression_char(*mask,insensitive,table)!=expression_char(*text,insensitive,table))
            return FALSE;
        mask++; text++; m--; n--;
    }
    if (!m) return !n;
    if (m==1 && *mask=='*') return TRUE;
    BYTE stack[261];
    BYTE *ends=n<ARRAY_SIZE(stack) ? stack : HeapAlloc(GetProcessHeap(),0,n+1);
    if (!ends) return FALSE;
    unsigned dot=n;
    for (unsigned j=0;j<n;j++) {
        ends[j+1]=FALSE;
        if (text[j]=='.') dot=j;
    }
    ends[0]=TRUE;
    for (unsigned i=0;i<m;i++) {
        WCHAR ch=mask[i];
        if (ch=='*' || ch=='<') {
            /* A DOS_STAR starting beyond the final period may still extend
             * to the end. Don't propagate a newly matched period past it. */
            BYTE reach=FALSE;
            for (unsigned j=0;j<n;j++) {
                reach|=ends[j];
                BYTE next=ends[j+1];
                ends[j+1]|=reach;
                if (ch=='<' && j==dot) {
                    if (j+1==n) break;
                    ends[j+1]=next;
                    reach=FALSE;
                }
            }
            while (i+1<m && mask[i+1]==ch) i++;
            continue;
        }
        WCHAR value=expression_char(ch,insensitive,table);
        for (unsigned j=n;j;j--) {
            WCHAR c=text[j-1];
            BOOL match=ch=='?' || (ch=='>' ? c!='.' : ch=='"' ? c=='.' :
                                   value==expression_char(c,insensitive,table));
            BOOL skip=(ch=='>' && (j==n || text[j]=='.')) || (ch=='"' && j==n);
            ends[j]=(ends[j-1] && match) || (ends[j] && skip);
        }
        ends[0]=ends[0] && ((ch=='>' && (!n || *text=='.')) || (ch=='"' && !n));
    }
    BOOLEAN matches=ends[n];
    if (ends!=stack) HeapFree(GetProcessHeap(),0,ends);
    return matches;
}

static HRSRC find_resource(HMODULE module,const void *type,const void *name,WORD lang,BOOL ansi)
{
    WCHAR *t=resource_name(type,ansi),*n=resource_name(name,ansi);
    const void *entry=NULL;
    LDR_RESOURCE_INFO info={(ULONG_PTR)t,(ULONG_PTR)n,lang};
    HMODULE image=module ? module : main_image();
    NTSTATUS status;
    if ((ULONG_PTR)image&3) status=find_datafile_resource(image,&info,&entry);
    else status=find_entry(image,&info,3,&entry,FALSE);
    if (status && !((ULONG_PTR)image&3)) {
        const DWORD error=GetLastError();
        if ((entry=mui_find_resource(image,&info))) {
            status=STATUS_SUCCESS;
            SetLastError(error);
        }
    }
    if (!IS_INTRESOURCE(t)) HeapFree(GetProcessHeap(),0,t);
    if (!IS_INTRESOURCE(n)) HeapFree(GetProcessHeap(),0,n);
    return set_ntstatus(status) ? (HRSRC)entry : NULL;
}
HRSRC WINAPI FindResourceExA(HMODULE m,LPCSTR t,LPCSTR n,WORD lang) { return find_resource(m,t,n,lang,TRUE); }
HRSRC WINAPI FindResourceExW(HMODULE m,LPCWSTR t,LPCWSTR n,WORD lang) { return find_resource(m,t,n,lang,FALSE); }

/* The default native search uses the same PE resource tree and locale
 * fallback as Wine. Other mapping modes and culture outputs are separate. */
NTSTATUS WINAPI ExecuteLdrResSearchResource(HMODULE image,const ULONG_PTR *path,ULONG count,ULONG flags,
                                           void **data,SIZE_T *length,WCHAR *culture,ULONG *culture_length)
{
    if (count!=3) return (NTSTATUS)0xc00000f1; /* STATUS_INVALID_PARAMETER_3 */
    if (!path || !image) return STATUS_INVALID_PARAMETER;
    if ((flags && (flags!=0x200 || !((ULONG_PTR)image&3))) || culture || culture_length)
        return STATUS_NOT_SUPPORTED;
    LDR_RESOURCE_INFO info={path[0],path[1],path[2]};
    const void *entry=NULL;
    NTSTATUS status;
    if ((ULONG_PTR)image&3) status=find_datafile_resource(image,&info,&entry);
    else {
        status=find_entry(image,&info,3,&entry,FALSE);
        if (status) {
            DWORD error=GetLastError();
            entry=mui_find_resource(image,&info);
            SetLastError(error);
            if (entry) status=STATUS_SUCCESS;
        }
    }
    if (status) return status;
    ULONG size;
    status=LdrAccessResource(image,entry,data,&size);
    if (!status && length) *length=size;
    return status;
}

__declspec(dllimport) NTSTATUS WINAPI RtlUnicodeToMultiByteN(LPSTR,DWORD,LPDWORD,LPCWSTR,DWORD);
#include "string-resource.h"

/* Return a borrowed counted string in the mapped RT_STRING block. */
NTSTATUS WINAPI RtlLoadString(HINSTANCE instance,UINT id,LPCWSTR locale,DWORD flags,
                              const WCHAR **out,USHORT *length,WCHAR *language,ULONG *language_size)
{
    if (!instance || !out || (flags & ~1u)) return (NTSTATUS)0xc000000d;
    *out=NULL;
    if (flags) return (NTSTATUS)0xc00000bb;
    WORD lang=LOWORD((ULONG_PTR)locale);
    if (!IS_INTRESOURCE(locale)) {
        LCID lcid=*locale ? LocaleNameToLCID(locale,LOCALE_ALLOW_NEUTRAL_NAMES) : 0;
        if (!lcid && *locale) return (NTSTATUS)0xc000000d;
        lang=LANGIDFROMLCID(lcid);
    }
    UINT count;
    const WCHAR *entry=string_resource_lang(instance,id,lang,&count);
    if (!entry) return (NTSTATUS)0xc000008b;
    *out=entry;
    if (length) *length=(USHORT)count;
    return 0;
}

void *memcpy(void *dst,const void *src,size_t n)
{
    for (size_t i=0;i<n;++i) ((BYTE *)dst)[i]=((const BYTE *)src)[i];
    return dst;
}

int WINAPI WideCharToMultiByte(UINT cp,DWORD flags,LPCWCH src,int len,LPSTR dst,int capacity,
                               LPCCH fallback,LPBOOL used)
{
    cp=resolve_codepage(cp);
    USHORT *table=conversion_table(cp);
    if ((!table && cp!=CP_UTF8) || !src || !len || len < -1 || capacity<0 ||
        (capacity && !dst) || (cp==CP_UTF8 && (fallback || used))) {
        resource_error(ERROR_INVALID_PARAMETER); return 0;
    }
    if (flags & ~(cp==CP_UTF8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS)) {
        resource_error(ERROR_INVALID_FLAGS); return 0;
    }
    if (len==-1) len=wide_length(src)+1;
    if (cp==CP_UTF8) return wcstombs_utf8(flags,src,len,dst,capacity,NULL,NULL);
    CPTABLEINFO info;
    init_codepage_table(table,&info);
    return wcstombs_codepage(&info,flags,src,len,dst,capacity,fallback,used);
}

LPSTR WINAPI GetCommandLineA(void)
{
    /* Wine retains command_lineA for the lifetime of the process. Construct
     * it on demand after the guest PEB and ANSI code page are available. */
    static void *volatile command;
    char *existing=InterlockedCompareExchangePointer(&command,NULL,NULL);
    if (existing) return existing;
    const WCHAR *wide=GetCommandLineW();
    int size=WideCharToMultiByte(CP_ACP,0,wide,-1,NULL,0,NULL,NULL);
    if (!size) return NULL;
    char *copy=HeapAlloc(GetProcessHeap(),0,size);
    if (!copy) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    if (!WideCharToMultiByte(CP_ACP,0,wide,-1,copy,size,NULL,NULL)) {
        HeapFree(GetProcessHeap(),0,copy);
        return NULL;
    }
    existing=InterlockedCompareExchangePointer(&command,copy,NULL);
    if (!existing) return copy;
    HeapFree(GetProcessHeap(),0,copy);
    return existing;
}

/* Adapt Wine kernelbase/memory.c and kernel32/heap.c's shared heap and
 * lock-count semantics to the browser kernel. Movable handles are opaque
 * guest tokens, never payload pointers. Validate both kinds against live
 * allocations before accessing memory; there is no host global heap. */
struct global_block
{
    struct global_block *next;
    HGLOBAL handle;
    void *bytes;
    SIZE_T size;
    UINT flags;
    BYTE locks;
    BOOL movable;
};

static struct global_block *global_blocks;
static RTL_CRITICAL_SECTION global_memory_cs = { .LockCount = -1 };

/* Caller holds global_memory_cs. */
static struct global_block **global_slot(HGLOBAL handle)
{
    struct global_block **slot = &global_blocks;
    while (*slot && (*slot)->handle != handle) slot = &(*slot)->next;
    return slot;
}

static HGLOBAL global_alloc(UINT flags, SIZE_T size, UINT allowed)
{
    if (flags & ~allowed) {
        resource_error(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    HANDLE heap = GetProcessHeap();
    struct global_block *entry = HeapAlloc(heap, 0, sizeof(*entry));
    if (!entry) goto failed;

    entry->movable = !!(flags & GMEM_MOVEABLE);
    entry->bytes = NULL;
    entry->size = size;
    entry->flags = flags & (GMEM_DISCARDABLE | GMEM_DDESHARE);
    entry->locks = 0;
    if (!entry->movable || size) {
        entry->bytes = HeapAlloc(heap, flags & GMEM_ZEROINIT ? HEAP_ZERO_MEMORY : 0, size ? size : 1);
        if (!entry->bytes) {
            HeapFree(heap, 0, entry);
            goto failed;
        }
    }
    entry->handle = entry->movable ? (HGLOBAL)&entry->handle : entry->bytes;
    HGLOBAL handle = entry->handle;
    EnterCriticalSection(&global_memory_cs);
    entry->next = global_blocks;
    global_blocks = entry;
    LeaveCriticalSection(&global_memory_cs);
    return handle;

failed:
    resource_error(ERROR_NOT_ENOUGH_MEMORY);
    return NULL;
}

HLOCAL WINAPI LocalAlloc(UINT flags, SIZE_T size)
{
    return global_alloc(flags, size, LMEM_MOVEABLE | LMEM_ZEROINIT | LMEM_DISCARDABLE);
}

HGLOBAL WINAPI GlobalAlloc(UINT flags, SIZE_T size)
{
    if (!(flags & GMEM_MOVEABLE) && !size) size = 1;
    return global_alloc(flags, size, GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_DISCARDABLE | GMEM_DDESHARE);
}

HLOCAL WINAPI LocalFree(HLOCAL handle)
{
    if (!handle) return NULL;
    EnterCriticalSection(&global_memory_cs);
    struct global_block **slot = global_slot(handle), *entry = *slot;
    if (entry) *slot = entry->next;
    LeaveCriticalSection(&global_memory_cs);
    HANDLE heap = GetProcessHeap();
    if (!entry) {
        /* Wine accepts fixed allocations produced by the process heap,
         * but never give the heap an arbitrary, unvalidated address. */
        if (HeapValidate(heap, 0, handle) && HeapFree(heap, 0, handle)) return NULL;
        resource_error(ERROR_INVALID_HANDLE);
        return handle;
    }

    if (entry->bytes) HeapFree(heap, 0, entry->bytes);
    HeapFree(heap, 0, entry);
    return NULL;
}

HGLOBAL WINAPI GlobalFree(HGLOBAL handle) { return LocalFree(handle); }

LPVOID WINAPI GlobalLock(HGLOBAL handle)
{
    DWORD error = ERROR_SUCCESS;
    void *result = NULL;
    if (!handle) return NULL;
    EnterCriticalSection(&global_memory_cs);
    struct global_block *entry = *global_slot(handle);
    if (!entry) error = ERROR_INVALID_HANDLE;
    else if (!(result = entry->bytes)) error = ERROR_DISCARDED;
    else if (entry->movable && entry->locks != 255) ++entry->locks;
    LeaveCriticalSection(&global_memory_cs);
    if (error == ERROR_INVALID_HANDLE && HeapValidate(GetProcessHeap(), 0, handle)) return handle;
    if (error) resource_error(error);
    return result;
}

static BOOL unlock_global_block(HGLOBAL handle, BOOL local)
{
    DWORD error = ERROR_SUCCESS;
    BOOL result = FALSE;
    EnterCriticalSection(&global_memory_cs);
    struct global_block *entry = *global_slot(handle);
    if (!entry) error = ERROR_INVALID_HANDLE;
    else if (!entry->movable) {
        result = !local;
        error = ERROR_NOT_LOCKED;
    }
    else if (!entry->locks) error = ERROR_NOT_LOCKED;
    else result = !!--entry->locks;
    LeaveCriticalSection(&global_memory_cs);
    if (error == ERROR_INVALID_HANDLE && handle && HeapValidate(GetProcessHeap(), 0, handle)) {
        if (!local) return TRUE;
        error = ERROR_NOT_LOCKED;
    }
    if (!result) resource_error(error);
    return result;
}

BOOL WINAPI GlobalUnlock(HGLOBAL handle)
{
    return unlock_global_block(handle, FALSE);
}

LPVOID WINAPI LocalLock(HLOCAL handle)
{
    return GlobalLock(handle);
}

BOOL WINAPI LocalUnlock(HLOCAL handle)
{
    return unlock_global_block(handle, TRUE);
}

/* Wine's GlobalHandle resolves the user value of a live heap allocation.
 * Guest movable allocations record that mapping in the shared local/global list. */
HGLOBAL WINAPI GlobalHandle(const void *pointer)
{
    if (!pointer) {
        resource_error(ERROR_INVALID_HANDLE);
        return NULL;
    }
    EnterCriticalSection(&global_memory_cs);
    const struct global_block *entry=global_blocks;
    while (entry && entry->bytes!=pointer) entry=entry->next;
    HGLOBAL result=entry ? entry->handle : NULL;
    if (!result && HeapValidate(GetProcessHeap(),0,pointer)) result=(HGLOBAL)pointer;
    LeaveCriticalSection(&global_memory_cs);
    if (!result) resource_error(ERROR_INVALID_HANDLE);
    return result;
}

/* Wine reports allocation attributes and the current movable-block lock count. */
UINT WINAPI GlobalFlags(HGLOBAL handle)
{
    UINT flags=0;
    EnterCriticalSection(&global_memory_cs);
    const struct global_block *entry=*global_slot(handle);
    if (entry && entry->movable) {
        flags=entry->flags | entry->locks;
        if (!entry->bytes) flags|=GMEM_DISCARDED;
    } else if (!entry && (!handle || !HeapValidate(GetProcessHeap(),0,handle))) {
        flags=GMEM_INVALID_HANDLE;
    }
    LeaveCriticalSection(&global_memory_cs);
    if (flags==GMEM_INVALID_HANDLE) SetLastError(ERROR_INVALID_HANDLE);
    return flags;
}

SIZE_T WINAPI GlobalSize(HGLOBAL handle)
{
    EnterCriticalSection(&global_memory_cs);
    struct global_block *entry = *global_slot(handle);
    SIZE_T size = entry ? entry->size : 0;
    BOOL invalid = !entry;
    LeaveCriticalSection(&global_memory_cs);
    if (invalid) {
        HANDLE heap = GetProcessHeap();
        if (handle && HeapValidate(heap, 0, handle)) {
            SIZE_T fixed_size = HeapSize(heap, 0, handle);
            if (fixed_size != (SIZE_T)-1) return fixed_size;
        }
        resource_error(ERROR_INVALID_HANDLE);
    }
    return size;
}

SIZE_T WINAPI LocalSize(HLOCAL handle)
{
    return GlobalSize(handle);
}

/* Wine GlobalReAlloc/LocalReAlloc semantics with the guest's movable handles. */
static HGLOBAL reallocate_global_block(HGLOBAL handle, SIZE_T size, UINT flags, BOOL local)
{
    HANDLE heap = GetProcessHeap();
    DWORD error = ERROR_INVALID_HANDLE;
    HGLOBAL result = NULL;
    EnterCriticalSection(&global_memory_cs);
    struct global_block *entry = *global_slot(handle);
    if (!entry && (!handle || !HeapValidate(heap, 0, handle))) goto done;

    if (flags & GMEM_MODIFY) {
        if (!local && (flags & GMEM_MOVEABLE) && (!entry || !entry->movable)) {
            if (!entry) {
                SIZE_T old_size = HeapSize(heap, 0, handle);
                if (old_size == (SIZE_T)-1) goto done;
                entry = HeapAlloc(heap, HEAP_ZERO_MEMORY, sizeof(*entry));
                if (!entry) {
                    error = ERROR_NOT_ENOUGH_MEMORY;
                    goto done;
                }
                entry->bytes = handle;
                entry->size = old_size;
                entry->next = global_blocks;
                global_blocks = entry;
            }
            entry->movable = TRUE;
            entry->handle = &entry->handle;
            handle = entry->handle;
        }
        if (entry && entry->movable) entry->flags |= flags & GMEM_DISCARDABLE;
        result = handle;
        goto done;
    }

    if (flags & GMEM_DISCARDABLE) {
        error = ERROR_INVALID_PARAMETER;
        goto done;
    }
    DWORD heap_flags = flags & GMEM_ZEROINIT ? HEAP_ZERO_MEMORY : 0;
    if (!(flags & GMEM_MOVEABLE) && (!entry || !entry->movable || entry->locks))
        heap_flags |= HEAP_REALLOC_IN_PLACE_ONLY;
    if (entry && entry->movable && !size) {
        if (entry->locks || !(flags & GMEM_MOVEABLE)) {
            error = ERROR_INVALID_PARAMETER;
            goto done;
        }
        if (entry->bytes) HeapFree(heap, 0, entry->bytes);
        entry->bytes = NULL;
        entry->size = 0;
        result = handle;
        goto done;
    }
    void *bytes = entry ? entry->bytes : handle;
    void *resized = bytes ? HeapReAlloc(heap, heap_flags, bytes, size) : HeapAlloc(heap, heap_flags, size);
    if (!resized) {
        error = ERROR_NOT_ENOUGH_MEMORY;
        goto done;
    }
    if (entry) {
        entry->bytes = resized;
        entry->size = size;
        if (!entry->movable) entry->handle = resized;
        result = entry->handle;
    } else result = resized;

done:
    LeaveCriticalSection(&global_memory_cs);
    if (!result) resource_error(error);
    return result;
}

HGLOBAL WINAPI GlobalReAlloc(HGLOBAL handle, SIZE_T size, UINT flags)
{
    return reallocate_global_block(handle, size, flags, FALSE);
}

HLOCAL WINAPI LocalReAlloc(HLOCAL handle, SIZE_T size, UINT flags)
{
    return reallocate_global_block(handle, size, flags, TRUE);
}

#include "kernelbase-pathcch.h"


/* Ordinal casing comes from the same guest NTDLL tables as the rest of Wine. */
__declspec(dllimport) LONG WINAPI RtlCompareUnicodeStrings(LPCWCH,SIZE_T,LPCWCH,SIZE_T,BOOLEAN);
#define lstrlenW wide_length
#define SetLastError resource_error
#include "wine-ordinal.inc"
#include "wine-ctype.inc"
#include "kernelbase-string-scripts.h"
#undef SetLastError
#undef lstrlenW
