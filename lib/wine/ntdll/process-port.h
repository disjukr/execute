#include "../../process/process-services.h"
#include "ntstatus.h"
#include "winbase.h"
#include "winerror.h"

extern unsigned process_call(unsigned, unsigned, unsigned, const WCHAR *, const WCHAR *, unsigned *);
extern unsigned validate_guest_process_token(ULONG_PTR handle);
#define SetLastError RtlSetLastWin32Error
#define GetLastError RtlGetLastWin32Error
#define RtlNtStatusToDosError RtlNtStatusToDosErrorNoTeb
#include "kernelbase.h"
#include "winioctl.h"
#include "wine/condrv.h"
#include <string.h>
WINE_DEFAULT_DEBUG_CHANNEL(process);
#define lstrlenW wcslen
NTSTATUS WINAPI NtResumeThread(HANDLE h, ULONG *previous)
{
    return process_call(RPC_THREAD_RESUME,HandleToULong(h),0,NULL,NULL,previous);
}
NTSTATUS WINAPI NtSuspendThread(HANDLE h, ULONG *previous)
{
    if ((ULONG_PTR)h > 0xffffffffu && h != (HANDLE)(LONG_PTR)-2) return STATUS_INVALID_HANDLE;
    return process_call(RPC_THREAD_SUSPEND,HandleToULong(h),0,NULL,NULL,previous);
}
NTSTATUS WINAPI NtWaitForSingleObject(HANDLE h, BOOLEAN alertable, const LARGE_INTEGER *timeout)
{
    if (timeout && timeout->QuadPart > 0) return STATUS_NOT_SUPPORTED;
    return process_call(alertable ? RPC_OBJECT_WAIT_ALERTABLE : RPC_OBJECT_WAIT,HandleToULong(h),
                        timeout ? -timeout->QuadPart / 10000 : INFINITE,NULL,NULL,NULL);
}
NTSTATUS WINAPI NtClose(HANDLE h) { return process_call(RPC_OBJECT_CLOSE,HandleToULong(h),0,NULL,NULL,NULL); }
static NTSTATUS query_basic(HANDLE h, PROCESSINFOCLASS cls, void *out, ULONG size, ULONG *returned)
{
    PROCESS_BASIC_INFORMATION *info = out;
    if (cls != ProcessBasicInformation || size != sizeof(*info)) return STATUS_INVALID_PARAMETER;
    return process_call(RPC_PROCESS_EXIT_CODE,HandleToULong(h),0,NULL,NULL,(unsigned *)&info->ExitStatus);
}
#define NtQueryInformationProcess query_basic

/* Resolve relative child images against the process working directory. */
static BOOL catalog_path(const WCHAR *name, WCHAR *out, DWORD capacity)
{
    size_t len = wcslen(name);
    BOOL absolute = len >= 3 && name[1] == ':' && (name[2] == '\\' || name[2] == '/');
    const UNICODE_STRING *cwd = &NtCurrentTeb()->Peb->ProcessParameters->CurrentDirectory.DosPath;
    size_t prefix = absolute ? 0 : cwd->Length / sizeof(WCHAR);
    if (!absolute && (*name == '\\' || *name == '/')) prefix = 2;
    if (!len || len + prefix >= capacity) return FALSE;
    memcpy(out,cwd->Buffer,prefix*sizeof(WCHAR));
    out += prefix;
    wcscpy(out,name);
    return TRUE;
}
static BOOL find_exe_file(const WCHAR *name, WCHAR *out, DWORD capacity)
{
    if (!catalog_path(name,out,capacity)) return set_ntstatus(STATUS_OBJECT_NAME_NOT_FOUND);
    NTSTATUS status = process_call(RPC_IMAGE_EXISTS,0,0,out,NULL,NULL);
    size_t len = wcslen(out);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND && len + 4 < capacity) {
        wcscpy(out + len,L".exe");
        status = process_call(RPC_IMAGE_EXISTS,0,0,out,NULL,NULL);
    }
    return set_ntstatus(status);
}
static NTSTATUS catalog_nt_path(const WCHAR *path, UNICODE_STRING *nt)
{
    WCHAR buf[MAX_PATH+4] = L"\\??\\";
    if (!catalog_path(path, buf+4, MAX_PATH)) return STATUS_OBJECT_PATH_NOT_FOUND;
    return RtlCreateUnicodeString(nt,buf) ? STATUS_SUCCESS : STATUS_NO_MEMORY;
}
#define RtlDosPathNameToNtPathName_U_WithStatus(path, nt, file, relative) catalog_nt_path(path,nt)
/* Both formatting calls in the pinned CreateProcess path quote a file name. */
static int quote_exe(WCHAR *out,size_t capacity,const WCHAR *format,const WCHAR *name,...)
{
    va_list args;
    va_start(args,name);
    const WCHAR *tail = format[4] ? va_arg(args,const WCHAR *) : L"";
    va_end(args);
    size_t n = wcslen(name), m = wcslen(tail);
    if (n+m+3 > capacity) return -1;
    out[0] = '"';
    memcpy(out+1,name,n*sizeof(*out));
    out[n+1] = '"';
    memcpy(out+n+2,tail,(m+1)*sizeof(*out));
    return n+m+2;
}
#define swprintf quote_exe

BOOL is_console_handle(HANDLE h)
{
    return ((ULONG_PTR)h & ~(ULONG_PTR)0x0ffffffc)==0x40000003;
}

NTSTATUS WINAPI NtCreateUserProcess(HANDLE *ph,HANDLE *th,ACCESS_MASK pa,ACCESS_MASK ta,
    OBJECT_ATTRIBUTES *po,OBJECT_ATTRIBUTES *to,ULONG flags,ULONG tflags,RTL_USER_PROCESS_PARAMETERS *params,
    PS_CREATE_INFO *info,PS_ATTRIBUTE_LIST *attrs)
{
    ULONG_PTR primary_token=0,job=0;
    DWORD64 child_policy=0;
    const HANDLE *handles=NULL;
    SIZE_T count=0;
    for (SIZE_T i=0; offsetof(PS_ATTRIBUTE_LIST,Attributes[i+1]) <= attrs->TotalLength; ++i) {
        const PS_ATTRIBUTE *attr=&attrs->Attributes[i];
        if (attr->Attribute==PS_ATTRIBUTE_JOB_LIST) {
            if (job || !attr->ValuePtr || attr->Size!=sizeof(HANDLE)) return STATUS_INVALID_PARAMETER;
            memcpy(&job,attr->ValuePtr,sizeof(job));
            if (!job || job>0xffffffffu) return STATUS_INVALID_HANDLE;
        }
        if (attr->Attribute==PS_ATTRIBUTE_CHILD_PROCESS_POLICY) {
            if (child_policy || !attr->ValuePtr || (attr->Size!=4 && attr->Size!=8))
                return STATUS_INVALID_PARAMETER;
            memcpy(&child_policy,attr->ValuePtr,attr->Size);
            if (child_policy&~(DWORD64)PROCESS_CREATION_CHILD_PROCESS_RESTRICTED) return STATUS_NOT_SUPPORTED;
        }
        if (attr->Attribute==PS_ATTRIBUTE_HANDLE_LIST) {
            if (handles || !attr->ValuePtr || attr->Size%sizeof(HANDLE) || attr->Size>1024*sizeof(HANDLE))
                return STATUS_INVALID_PARAMETER;
            handles=attr->ValuePtr;
            count=attr->Size/sizeof(HANDLE);
        }
        if (attr->Attribute!=PS_ATTRIBUTE_TOKEN) continue;
        if (attr->Size!=sizeof(HANDLE)) return STATUS_INVALID_PARAMETER;
        NTSTATUS status=validate_guest_process_token(attr->Value);
        if (status) return status;
        primary_token=attr->Value;
    }
    unsigned ids[4];
    /* Marshal normalized Wine parameters before the caller releases them.
     * The broker validates the handle list against the parent's namespace. */
    const ULONG_PTR startup[]={
        (ULONG_PTR)params->CommandLine.Buffer,(ULONG_PTR)params->CurrentDirectory.DosPath.Buffer,
        (ULONG_PTR)params->Environment,params->EnvironmentSize,
        (ULONG_PTR)params->hStdInput,(ULONG_PTR)params->hStdOutput,(ULONG_PTR)params->hStdError,
        (ULONG_PTR)params->ConsoleHandle,(ULONG_PTR)handles,count,!!(flags & PROCESS_CREATE_FLAGS_INHERIT_HANDLES),
        !!(flags & PROCESS_CREATE_FLAGS_BREAKAWAY),job,child_policy,primary_token
    };
    NTSTATUS status = process_call(RPC_PROCESS_CREATE,!!primary_token,1,params->ImagePathName.Buffer,
                                   (const WCHAR *)startup,ids);
    if (status) return status;
    *ph = ULongToHandle(ids[0]);
    *th = ULongToHandle(ids[1]);
    for (SIZE_T i=0; offsetof(PS_ATTRIBUTE_LIST, Attributes[i+1]) <= attrs->TotalLength; ++i) {
        if (attrs->Attributes[i].Attribute == PS_ATTRIBUTE_CLIENT_ID) {
            CLIENT_ID *client = attrs->Attributes[i].ValuePtr;
            client->UniqueProcess = ULongToHandle(ids[2]);
            client->UniqueThread = ULongToHandle(ids[3]);
        }
    }
    return STATUS_SUCCESS;
}

extern NTSTATUS new_guest_thread(SIZE_T, SIZE_T, PRTL_THREAD_START_ROUTINE, void *, DWORD, ULONG *, HANDLE *, TEB **, KAFFINITY);
NTSTATUS WINAPI NtCreateThreadEx(HANDLE *handle, ACCESS_MASK access, OBJECT_ATTRIBUTES *attr, HANDLE process,
                                 PRTL_THREAD_START_ROUTINE start, void *arg, ULONG flags, ULONG_PTR zero_bits,
                                 SIZE_T commit, SIZE_T reserve, PS_ATTRIBUTE_LIST *attrs)
{
    if (process != NtCurrentProcess() || zero_bits || (flags & ~THREAD_CREATE_FLAGS_CREATE_SUSPENDED) ||
        (attr && (attr->Attributes || attr->SecurityDescriptor))) return STATUS_NOT_SUPPORTED;
    ULONG tid;
    TEB *teb;
    KAFFINITY mask=0;
    /* The guest has a single processor group. Pass its affinity to the
       scheduler before the thread can be resumed or observed. */
    for (SIZE_T i=0; offsetof(PS_ATTRIBUTE_LIST,Attributes[i+1]) <= attrs->TotalLength; ++i) {
        const PS_ATTRIBUTE *in=&attrs->Attributes[i];
        if (in->Attribute!=PS_ATTRIBUTE_GROUP_AFFINITY) continue;
        const GROUP_AFFINITY *group=in->ValuePtr;
        if (!group || in->Size!=sizeof(*group) || group->Group || !group->Mask ||
            group->Reserved[0] || group->Reserved[1] || group->Reserved[2]) return STATUS_INVALID_PARAMETER;
        mask=group->Mask;
    }
    NTSTATUS status = new_guest_thread(reserve,commit,start,arg,flags,&tid,handle,&teb,mask);
    if (status) return status;
    for (SIZE_T i=0; offsetof(PS_ATTRIBUTE_LIST,Attributes[i+1]) <= attrs->TotalLength; ++i) {
        PS_ATTRIBUTE *out = &attrs->Attributes[i];
        if (out->Attribute == PS_ATTRIBUTE_CLIENT_ID) {
            CLIENT_ID *id = out->ValuePtr;
            id->UniqueThread = ULongToHandle(tid);
            id->UniqueProcess = NtCurrentTeb()->ClientId.UniqueProcess;
        } else if (out->Attribute == PS_ATTRIBUTE_TEB_ADDRESS) *(TEB **)out->ValuePtr = teb;
    }
    return STATUS_SUCCESS;
}
static NTSTATUS query_thread(HANDLE h, THREADINFOCLASS cls, void *out, ULONG size, ULONG *returned)
{
    if (cls == ThreadAmILastThread && h == NtCurrentThread() && size == sizeof(ULONG))
        return process_call(RPC_THREAD_IS_LAST,HandleToULong(h),0,NULL,NULL,out);
    if (cls != ThreadBasicInformation || size != sizeof(THREAD_BASIC_INFORMATION)) return STATUS_INVALID_PARAMETER;
    return process_call(RPC_THREAD_EXIT_CODE,HandleToULong(h),0,NULL,NULL,(unsigned *)&((THREAD_BASIC_INFORMATION *)out)->ExitStatus);
}
#define NtQueryInformationThread query_thread

extern void end_thread(void) __attribute__((noreturn));
NTSTATUS WINAPI NtTerminateThread(HANDLE thread, LONG code)
{
    if (thread != NtCurrentThread()) return STATUS_NOT_SUPPORTED;
    unsigned last;
    NTSTATUS status = process_call(RPC_THREAD_EXIT,HandleToULong(thread),code,NULL,NULL,&last);
    if (status) return status;
    if (last) RtlExitUserProcess(code);
    end_thread();
}
