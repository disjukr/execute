/* Win32 adapters for Execute's compact Wine-backed kernel. */
#define _KERNEL32_
#define _NORMALIZE_
#define __fastfail execute_kernelbase_header_fastfail
#include "ntstatus.h"
#include "windef.h"
#include "winbase.h"
#include "wincon.h"
#include "fileapi.h"
#include "winuser.h"
#include "winerror.h"
#include "lmerr.h"
#include "winnls.h"
#include "winreg.h"
#include "psapi.h"
#define __WINESRC__
#include "winternl.h"
#undef __WINESRC__
#include "ddk/wdm.h"
#include <limits.h>
#include <stdarg.h>
#include "../../process/layout.h"
#include "../../process/registry-handle.h"
#include "../../process/process-services.h"
#include "../../process/vm-usage.h"
#include "../wow64/module-requests.h"
#undef __fastfail

#define DECLSPEC_HOTPATCH
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ERR(...) ((void)0)
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))

NTSYSAPI NTSTATUS WINAPI NtDeleteValueKey(HANDLE,const UNICODE_STRING *);

/* Predefined hives are resolved by the broker on every operation. No
 * process-wide cached key survives a change in thread impersonation. */
LSTATUS WINAPI execute_RegDisablePredefinedCache(void) { return ERROR_SUCCESS; }
LSTATUS WINAPI execute_RegDisablePredefinedCacheEx(void) { return ERROR_SUCCESS; }

/* Wine falls back to opening the current-user hive when no thread SID
 * is available. The registry broker already scopes HKCU to the guest. */
LSTATUS WINAPI execute_RegOpenCurrentUser(REGSAM access,PHKEY result)
{
    if (!result) return ERROR_INVALID_PARAMETER;
    return RegOpenKeyExW(HKEY_CURRENT_USER,L"",0,access,result);
}

NTSTATUS WINAPI OpenGlobalizationUserSettingsKey(ACCESS_MASK access,void *user,HKEY *result)
{
    if (!result) return STATUS_INVALID_PARAMETER;
    /* The desktop guest has one current user and no session user selector. */
    HKEY key;
    const LSTATUS status=execute_RegOpenCurrentUser(access,&key);
    switch (status) {
    case ERROR_SUCCESS: {
        const ULONG_PTR id=(ULONG_PTR)key;
        if (!id || id>GUEST_REGISTRY_ID_MASK) {
            RegCloseKey(key);
            return STATUS_INVALID_HANDLE;
        }
        *result=(HKEY)(ULONG_PTR)(GUEST_REGISTRY_HANDLE|id);
        return STATUS_SUCCESS;
    }
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
        return STATUS_OBJECT_NAME_NOT_FOUND;
    case ERROR_ACCESS_DENIED: return STATUS_ACCESS_DENIED;
    case ERROR_INVALID_HANDLE: return STATUS_INVALID_HANDLE;
    case ERROR_INVALID_PARAMETER: return STATUS_INVALID_PARAMETER;
    default: return STATUS_UNSUCCESSFUL;
    }
}

static void registry_copy(void *destination, const void *source, SIZE_T size)
{
    BYTE *out = destination;
    const BYTE *in = source;
    while (size--) *out++ = *in++;
}

static void registry_zero(void *destination, SIZE_T size)
{
    BYTE *out = destination;
    while (size--) *out++ = 0;
}

static INT guest_wide_length(const WCHAR *text)
{
    const WCHAR *end = text;
    while (*end) ++end;
    return end - text;
}

/* The guest tracks out-of-process exception handler registrations locally.
 * No handler is loaded into the app or forwarded to a host crash collector. */
static DWORD wer_flags;

HRESULT WINAPI WerSetFlags(DWORD flags)
{
    __atomic_store_n(&wer_flags,flags,__ATOMIC_RELEASE);
    return S_OK;
}

HRESULT WINAPI WerGetFlags(HANDLE process,DWORD *flags)
{
    if (!flags) return E_INVALIDARG;
    if (process!=GetCurrentProcess()) {
        DWORD id=GetProcessId(process);
        if (!id) return HRESULT_FROM_WIN32(GetLastError());
        if (id!=GetCurrentProcessId()) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    }
    *flags=__atomic_load_n(&wer_flags,__ATOMIC_ACQUIRE);
    return S_OK;
}

static RTL_SRWLOCK wer_lock;
static struct {
    WCHAR *path;
    void *context;
} wer_modules[16]; /* WER_MAX_REGISTERED_RUNTIME_EXCEPTION_MODULES */

static HRESULT guest_wer_module(LPCWSTR path,void *context,BOOL add)
{
    if (!path || !*path) return E_INVALIDARG;
    WCHAR *copy=NULL;
    if (add) {
        SIZE_T size=(guest_wide_length(path)+1)*sizeof(WCHAR);
        copy=HeapAlloc(GetProcessHeap(),0,size);
        if (!copy) return E_OUTOFMEMORY;
        registry_copy(copy,path,size);
    }
    HRESULT result=HRESULT_FROM_WIN32(add ? ERROR_INSUFFICIENT_BUFFER : ERROR_NOT_FOUND);
    unsigned free_slot=ARRAY_SIZE(wer_modules);
    RtlAcquireSRWLockExclusive(&wer_lock);
    for (unsigned i=0;i<ARRAY_SIZE(wer_modules);i++) {
        if (!wer_modules[i].path) { free_slot=i; continue; }
        if (wer_modules[i].context!=context || lstrcmpiW(wer_modules[i].path,path)) continue;
        if (!add) {
            copy=wer_modules[i].path;
            wer_modules[i].path=NULL;
            wer_modules[i].context=NULL;
        }
        result=S_OK;
        break;
    }
    if (add && result!=S_OK && free_slot<ARRAY_SIZE(wer_modules)) {
        wer_modules[free_slot].path=copy;
        wer_modules[free_slot].context=context;
        copy=NULL;
        result=S_OK;
    }
    RtlReleaseSRWLockExclusive(&wer_lock);
    if (copy) HeapFree(GetProcessHeap(),0,copy);
    return result;
}
HRESULT WINAPI WerRegisterRuntimeExceptionModule(LPCWSTR path,void *context)
{
    return guest_wer_module(path,context,TRUE);
}
HRESULT WINAPI WerUnregisterRuntimeExceptionModule(LPCWSTR path,void *context)
{
    return guest_wer_module(path,context,FALSE);
}

static BOOL registry_resource_id(const WCHAR *text,UINT *id)
{
    UINT value=0;
    if (!*text) return FALSE;
    while (*text) {
        if (*text<L'0' || *text>L'9') return FALSE;
        value=10*value+(*text++-L'0');
        if (value>0xffff) return FALSE;
    }
    *id=value;
    return TRUE;
}

static BOOL guest_version_guid_equal(const GUID *left,const GUID *right)
{
    const BYTE *a=(const BYTE *)left,*b=(const BYTE *)right;
    for (SIZE_T i=0;i<sizeof(*left);++i) if (a[i]!=b[i]) return FALSE;
    return TRUE;
}

static void guest_version_wide_copy(WCHAR *out,const WCHAR *in)
{
    while ((*out++=*in++)) {}
}

static BOOL set_ntstatus(NTSTATUS status)
{
    if (status) RtlSetLastWin32ErrorAndNtStatusFromNtStatus(status);
    return !status;
}

#include "kernelbase-file-overlap.h"

unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
BOOL WINAPI SetDllDirectoryW(const WCHAR *path)
{
    DWORD result=GuiRequest(NULL,GUI_SET_DLL_DIRECTORY,0,(unsigned *)path);
    if (result) SetLastError(result);
    return !result;
}

/* The process server owns the directory used for DLL lookup, including
 * changes from other guest threads. Query and copy the same value. */
static NTSTATUS guest_get_dll_directory(UNICODE_STRING *dir)
{
    UINT capacity=dir->Buffer ? dir->MaximumLength/sizeof(WCHAR) : 0;
    UINT need=GuiRequest(NULL,GUI_SET_DLL_DIRECTORY,capacity+1,(unsigned *)dir->Buffer);
    if (!need || need>UNICODE_STRING_MAX_CHARS) return STATUS_INVALID_PARAMETER;
    if (need>capacity) {
        dir->Length=need*sizeof(WCHAR);
        return STATUS_BUFFER_TOO_SMALL;
    }
    dir->Length=(need-1)*sizeof(WCHAR);
    return STATUS_SUCCESS;
}

/* Wine's RtlCreateEnvironment owns the PEB lock and process heap. The Ex
 * variant can also clone an explicit block or convert an ANSI/OEM block. */
NTSTATUS WINAPI execute_RtlCreateEnvironmentEx(const void *source,WCHAR **out,ULONG flags)
{
    enum { translate=1, from_oem=2, empty=4 };
    if (!out) return STATUS_INVALID_PARAMETER_2;
    if (flags && flags!=translate && flags!=(translate|from_oem) && flags!=empty)
        return STATUS_INVALID_PARAMETER_3;
    if (!source) {
        if (flags&translate) return STATUS_INVALID_PARAMETER_MIX;
        return RtlCreateEnvironment(flags!=empty,out);
    }
    if (flags==empty) return STATUS_INVALID_PARAMETER_MIX;

    SIZE_T n=0;
    if (flags&translate) {
        const char *bytes=source;
        while (bytes[n]) {
            do { if (++n>=INT_MAX-1) return STATUS_NAME_TOO_LONG; } while (bytes[n]);
            ++n;
        }
    } else {
        const WCHAR *wide=source;
        while (wide[n]) {
            do { if (++n>=INT_MAX-1) return STATUS_NAME_TOO_LONG; } while (wide[n]);
            ++n;
        }
    }
    ++n; /* final NUL after the last variable */
    WCHAR *copy=HeapAlloc(GetProcessHeap(),0,n*sizeof(WCHAR));
    if (!copy) return STATUS_NO_MEMORY;
    if (!(flags&translate)) registry_copy(copy,source,n*sizeof(WCHAR));
    else if (!MultiByteToWideChar(flags&from_oem ? CP_OEMCP : CP_ACP,0,source,n,copy,n)) {
        HeapFree(GetProcessHeap(),0,copy);
        return STATUS_NO_UNICODE_TRANSLATION;
    }
    *out=copy;
    return STATUS_SUCCESS;
}

BOOL WINAPI execute_GetOsSafeBootMode(DWORD *flags)
{
    if (!flags) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *flags=((const KUSER_SHARED_DATA *)EXECUTE_SHARED_USER_DATA)->SafeBootMode;
    return TRUE;
}

static LONGLONG guest_time_zone_bias(void)
{
    /* Wine's conversion subtracts the active bias. The compact guest keeps
     * its own UTC zone in shared data and does not consult the desktop zone. */
    const volatile KSYSTEM_TIME *bias =
        &((const KUSER_SHARED_DATA *)EXECUTE_SHARED_USER_DATA)->TimeZoneBias;
    LONG high;
    ULONG low;
    do {
        high = bias->High1Time;
        low = bias->LowPart;
    } while (bias->High2Time != high);
    return (LONGLONG)(((ULONGLONG)(ULONG)high << 32) | low);
}

static NTSTATUS guest_local_time_to_system(const LARGE_INTEGER *local, LARGE_INTEGER *system)
{
    system->QuadPart=local->QuadPart+guest_time_zone_bias();
    return STATUS_SUCCESS;
}

static void guest_system_time_to_local(const LARGE_INTEGER *system, LARGE_INTEGER *local)
{
    local->QuadPart=system->QuadPart-guest_time_zone_bias();
}

DWORD WINAPI GetDynamicTimeZoneInformation(DYNAMIC_TIME_ZONE_INFORMATION *info)
{
    if (!info) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return TIME_ZONE_ID_INVALID;
    }
    DYNAMIC_TIME_ZONE_INFORMATION utc={0};
    utc.Bias=guest_time_zone_bias()/600000000;
    guest_version_wide_copy(utc.StandardName,L"Coordinated Universal Time");
    guest_version_wide_copy(utc.DaylightName,L"Coordinated Universal Time");
    guest_version_wide_copy(utc.TimeZoneKeyName,L"UTC");
    registry_copy(info,&utc,sizeof(utc));
    return TIME_ZONE_ID_UNKNOWN;
}

DWORD WINAPI GetTimeZoneInformation(TIME_ZONE_INFORMATION *info)
{
    DYNAMIC_TIME_ZONE_INFORMATION zone;
    if (!info) { SetLastError(ERROR_INVALID_PARAMETER); return TIME_ZONE_ID_INVALID; }
    DWORD result=GetDynamicTimeZoneInformation(&zone);
    if (result!=TIME_ZONE_ID_INVALID) registry_copy(info,&zone,sizeof(*info));
    return result;
}

BOOL WINAPI GetOsManufacturingMode(BOOL *enabled)
{
    if (!enabled) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    /* A browser process group always represents a running desktop. */
    *enabled=FALSE;
    return TRUE;
}

unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
static NTSTATUS guest_query_thread_times(HANDLE thread,KERNEL_USER_TIMES *times)
{
    if ((ULONG_PTR)thread>MAXDWORD && thread!=GetCurrentThread()) return STATUS_INVALID_HANDLE;
    return GuiRequest((HWND)thread,GUI_THREAD_TIMES,0,(unsigned *)times);
}

static BOOL guest_query_cycles(HANDLE handle,HANDLE current,unsigned mode,ULONG64 *cycles)
{
    if (!cycles) return set_ntstatus(STATUS_INVALID_PARAMETER);
    if ((ULONG_PTR)handle>MAXDWORD && handle!=current) return set_ntstatus(STATUS_INVALID_HANDLE);
    ULONG64 value;
    if (!set_ntstatus(GuiRequest((HWND)handle,GUI_THREAD_TIMES,mode,(unsigned *)&value))) return FALSE;
    *cycles=value;
    return TRUE;
}

BOOL WINAPI QueryThreadCycleTime(HANDLE thread,ULONG64 *cycles)
{
    return guest_query_cycles(thread,GetCurrentThread(),2,cycles);
}

BOOL WINAPI QueryProcessCycleTime(HANDLE process,ULONG64 *cycles)
{
    return guest_query_cycles(process,GetCurrentProcess(),3,cycles);
}

static NTSTATUS guest_query_process_priority(HANDLE process,PROCESS_PRIORITY_CLASS *priority)
{
    if ((ULONG_PTR)process>MAXDWORD && process!=GetCurrentProcess()) return STATUS_INVALID_HANDLE;
    unsigned value=0;
    const NTSTATUS status=GuiRequest((HWND)process,GUI_PROCESS_PRIORITY_CLASS,0,&value);
    if (!status) *priority=(PROCESS_PRIORITY_CLASS){FALSE,(UCHAR)value};
    return status;
}

static NTSTATUS guest_set_process_priority(HANDLE process,UCHAR priority)
{
    if ((ULONG_PTR)process>MAXDWORD && process!=GetCurrentProcess()) return STATUS_INVALID_HANDLE;
    return GuiRequest((HWND)process,GUI_PROCESS_PRIORITY_CLASS,priority,NULL);
}

struct guest_working_set {
    SIZE_T min,max;
    DWORD flags;
};

BOOL WINAPI GetProcessWorkingSetSizeEx(HANDLE process,SIZE_T *low,SIZE_T *high,DWORD *flags)
{
    struct guest_working_set limits;
    if ((ULONG_PTR)process>MAXDWORD && process!=GetCurrentProcess()) return set_ntstatus(STATUS_INVALID_HANDLE);
    if (!set_ntstatus(GuiRequest((HWND)process,GUI_PROCESS_WORKING_SET,0,(unsigned *)&limits))) return FALSE;
    if (low) *low=limits.min;
    if (high) *high=limits.max;
    if (flags) *flags=QUOTA_LIMITS_HARDWS_MIN_DISABLE|QUOTA_LIMITS_HARDWS_MAX_DISABLE;
    return TRUE;
}

BOOL WINAPI SetProcessWorkingSetSizeEx(HANDLE process,SIZE_T low,SIZE_T high,DWORD flags)
{
    struct guest_working_set limits={low,high,flags};
    if ((ULONG_PTR)process>MAXDWORD && process!=GetCurrentProcess()) return set_ntstatus(STATUS_INVALID_HANDLE);
    return set_ntstatus(GuiRequest((HWND)process,GUI_PROCESS_WORKING_SET,1,(unsigned *)&limits));
}

struct process_memory_counters_ex {
    PROCESS_MEMORY_COUNTERS base;
    SIZE_T private_usage;
};

static NTSTATUS guest_query_process_memory(HANDLE process,VM_COUNTERS *counters)
{
    if (process!=GetCurrentProcess()) {
        const DWORD id=GetProcessId(process);
        if (!id) return GetLastError()==ERROR_ACCESS_DENIED ? STATUS_ACCESS_DENIED : STATUS_INVALID_HANDLE;
        if (id!=GetCurrentProcessId()) return STATUS_NOT_SUPPORTED;
    }
    struct vm_usage usage;
    const NTSTATUS status=GuiRequest(NULL,GUI_PROCESS_VM_USAGE,0,(unsigned *)&usage);
    if (status) return status;
    /* Resident pages stay mapped in the guest. Guest kernel pool and
       demand paging are absent from the emulator's memory model. */
    registry_zero(counters,sizeof(*counters));
    counters->WorkingSetSize=usage.resident;
    counters->PeakWorkingSetSize=usage.peak_resident;
    counters->PagefileUsage=usage.private_commit;
    counters->PeakPagefileUsage=usage.peak_private_commit;
    return STATUS_SUCCESS;
}

static void guest_query_ui_language(LANGID *language)
{
    *language = LANGIDFROMLCID(EXECUTE_UI_LANGID);
}

static BOOL local_data_range(const void *base,SIZE_T size,BOOL write);

static BOOL process_mode_buffer(const void *buffer,SIZE_T size,BOOL write)
{
    const DWORD saved=GetLastError();
    const BOOL available=buffer && local_data_range(buffer,size,write);
    SetLastError(saved);
    return available;
}

NTSTATUS WINAPI execute_set_process(HANDLE process,PROCESSINFOCLASS cls,const void *info,ULONG size)
{
    if (cls!=ProcessDefaultHardErrorMode && cls!=ProcessExecuteFlags) return STATUS_NOT_IMPLEMENTED;
    if (process!=GetCurrentProcess()) {
        const DWORD saved=GetLastError(),id=GetProcessId(process),error=GetLastError();
        SetLastError(saved);
        if (!id) return error==ERROR_ACCESS_DENIED ? STATUS_ACCESS_DENIED : STATUS_INVALID_HANDLE;
        return STATUS_NOT_SUPPORTED;
    }
    if (size!=sizeof(UINT)) return STATUS_INVALID_PARAMETER;
    if (!process_mode_buffer(info,size,FALSE)) return STATUS_ACCESS_VIOLATION;
    if (cls==ProcessExecuteFlags) {
        /* Execute permissions are permanent for the lifetime of this VM.
         * No process can opt out or enable ATL thunk execution. */
        return STATUS_ACCESS_DENIED;
    }
    UINT mode;
    registry_copy(&mode,info,sizeof(mode));
    SetErrorMode(mode);
    return STATUS_SUCCESS;
}

BOOL WINAPI SetProcessDEPPolicy(DWORD flags)
{
    BOOL wow;
    if (!IsWow64Process(GetCurrentProcess(),&wow)) return FALSE;
    if (!wow) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    ULONG options=0;
    if (flags & PROCESS_DEP_ENABLE) options|=MEM_EXECUTE_OPTION_DISABLE|MEM_EXECUTE_OPTION_PERMANENT;
    if (flags & PROCESS_DEP_DISABLE_ATL_THUNK_EMULATION) options|=MEM_EXECUTE_OPTION_DISABLE_THUNK_EMULATION;
    return set_ntstatus(execute_set_process(GetCurrentProcess(),ProcessExecuteFlags,&options,sizeof(options)));
}

/* Use the same DOS device map as QueryDosDeviceW. Keep the path tail
 * in the caller's PEB or the server's temporary image name buffer. */
enum { IMAGE_PATH_CHARS=USHRT_MAX/sizeof(WCHAR)+1, IMAGE_DEVICE_CHARS=64 };
struct process_image_name {
    WCHAR device[IMAGE_DEVICE_CHARS];
    ULONG prefix, length;
    const WCHAR *tail;
};

static NTSTATUS process_image_name(struct process_image_name *image,const UNICODE_STRING *text,BOOL native)
{
    image->prefix=0;
    image->length=text->Length/sizeof(WCHAR);
    image->tail=text->Buffer;
    if (!native) return STATUS_SUCCESS;

    const WCHAR *path=image->tail;
    if (image->length>=4 && path[0]=='\\' && (path[1]=='\\' || path[1]=='?') &&
        path[2]=='?' && path[3]=='\\') {
        image->length-=4;
        path+=4;
    }
    if (image->length>=3 && path[1]==':' && path[2]=='\\') {
        WCHAR drive[]={path[0],':',0};
        DWORD saved=GetLastError();
        DWORD count=QueryDosDeviceW(drive,image->device,ARRAY_SIZE(image->device));
        SetLastError(saved);
        if (!count) return STATUS_NO_SUCH_DEVICE;
        while (image->prefix<count && image->device[image->prefix]) image->prefix++;
        path+=2;
        image->length-=2;
    } else if (image->length>=3 && path[0]=='\\' && path[1]=='\\') {
        static const WCHAR mup[]=L"\\Device\\Mup";
        registry_copy(image->device,mup,sizeof(mup));
        image->prefix=ARRAY_SIZE(mup)-1;
        path++;
        image->length--;
    } else return STATUS_NO_SUCH_DEVICE;
    image->tail=path;
    return STATUS_SUCCESS;
}

static void copy_process_name(WCHAR *buffer,const struct process_image_name *image)
{
    if (image->prefix) registry_copy(buffer,image->device,image->prefix*sizeof(WCHAR));
    if (image->length) registry_copy(buffer+image->prefix,image->tail,image->length*sizeof(WCHAR));
    buffer[image->prefix+image->length]=0;
}

/* A real handle can refer to a suspended or already exited process.
 * The Wine server retains its launch path and checks query rights. */
static NTSTATUS lookup_process_image(HANDLE process,BOOL native,struct process_image_name *image,WCHAR **owned)
{
    *owned=NULL;
    if (process==GetCurrentProcess())
        return process_image_name(image,&NtCurrentTeb()->Peb->ProcessParameters->ImagePathName,native);
    if (!process || (ULONG_PTR)process>MAXDWORD) return STATUS_INVALID_HANDLE;
    const DWORD capacity=IMAGE_PATH_CHARS;
    *owned=HeapAlloc(GetProcessHeap(),0,capacity*sizeof(WCHAR));
    if (!*owned) return STATUS_NO_MEMORY;
    DWORD length=GuiRequest((HWND)process,GUI_PROCESS_IMAGE_NAME,capacity,(unsigned *)*owned);
    if (length&0x80000000) return length;
    if (length>=capacity) return STATUS_NAME_TOO_LONG;
    UNICODE_STRING path={length*sizeof(WCHAR),length*sizeof(WCHAR),*owned};
    return process_image_name(image,&path,native);
}

static NTSTATUS write_process_string(const struct process_image_name *name,void *out,ULONG size,ULONG *returned)
{
    ULONG bytes=(name->prefix+name->length)*sizeof(WCHAR);
    if (bytes+sizeof(WCHAR)>USHRT_MAX) return STATUS_NAME_TOO_LONG;
    ULONG needed=sizeof(UNICODE_STRING)+bytes+sizeof(WCHAR);
    if (returned) *returned=needed;
    if (size<needed) return STATUS_INFO_LENGTH_MISMATCH;
    if (!out) return STATUS_ACCESS_VIOLATION;
    UNICODE_STRING *result=out;
    result->Length=bytes;
    result->MaximumLength=bytes+sizeof(WCHAR);
    result->Buffer=(WCHAR *)(result+1);
    copy_process_name(result->Buffer,name);
    return STATUS_SUCCESS;
}

/* ProcessWindowInformation is a counted title directly after the flags
 * and byte count. The image and command-line classes instead use Wine's
 * inline UNICODE_STRING layout (ntdll/unix/process.c). */
NTSTATUS WINAPI execute_query_process(HANDLE process,PROCESSINFOCLASS cls,void *out,ULONG size,ULONG *returned)
{
    if (cls==ProcessDebugPort) {
        unsigned attached;
        if (size!=sizeof(DWORD_PTR)) return STATUS_INFO_LENGTH_MISMATCH;
        if (!process_mode_buffer(out,size,TRUE) ||
            (returned && !process_mode_buffer(returned,sizeof(*returned),TRUE))) return STATUS_ACCESS_VIOLATION;
        if ((ULONG_PTR)process>MAXDWORD && process!=GetCurrentProcess()) return STATUS_INVALID_HANDLE;
        NTSTATUS status=GuiRequest(NULL,GUI_PROCESS_DEBUG_PORT,(ULONG_PTR)process,&attached);
        if (status) return status;
        *(DWORD_PTR *)out=attached ? ~(DWORD_PTR)0 : 0;
        if (returned) *returned=size;
        return STATUS_SUCCESS;
    }
    if (cls==ProcessBasicInformation) {
        PROCESS_BASIC_INFORMATION info={0};
        unsigned fields[4];
        if (size!=sizeof(info)) return STATUS_INFO_LENGTH_MISMATCH;
        if (returned && !process_mode_buffer(returned,sizeof(*returned),TRUE)) return STATUS_ACCESS_VIOLATION;
        if (!process_mode_buffer(out,sizeof(info),TRUE)) return STATUS_ACCESS_VIOLATION;
        if ((ULONG_PTR)process>MAXDWORD && process!=GetCurrentProcess()) return STATUS_INVALID_HANDLE;
        NTSTATUS status=GuiRequest(NULL,GUI_PROCESS_QUERY_ID,(ULONG_PTR)process,fields);
        if (status) return status;
        /* start_process places the PEB immediately after the initial TEB
         * at the same guest VA in each independent process address space. */
        info.UniqueProcessId=fields[0];
        info.InheritedFromUniqueProcessId=fields[1];
        info.BasePriority=fields[2];
        info.ExitStatus=fields[3];
        if (fields[3]==STILL_ACTIVE || fields[0]==GetCurrentProcessId()) info.PebBaseAddress=NtCurrentTeb()->Peb;
        SYSTEM_INFO system;
        GetSystemInfo(&system);
        info.AffinityMask=system.dwActiveProcessorMask;
        registry_copy(out,&info,sizeof(info));
        if (returned) *returned=sizeof(info);
        return STATUS_SUCCESS;
    }
    if (cls==ProcessHandleTable) {
        if ((size && !process_mode_buffer(out,size,TRUE)) ||
            (returned && !process_mode_buffer(returned,sizeof(*returned),TRUE))) return STATUS_ACCESS_VIOLATION;
        if ((ULONG_PTR)process>MAXDWORD && process!=GetCurrentProcess()) return STATUS_INVALID_HANDLE;
        ULONG_PTR args[]={(ULONG_PTR)out,size};
        NTSTATUS status=GuiRequest(NULL,GUI_PROCESS_HANDLE_TABLE,(ULONG_PTR)process,(unsigned *)args);
        if (returned && (!status || status==STATUS_INFO_LENGTH_MISMATCH)) *returned=args[1];
        return status;
    }
    if (cls==ProcessHandleCount) {
        if (size!=sizeof(ULONG)) return STATUS_INFO_LENGTH_MISMATCH;
        if (!process_mode_buffer(out,size,TRUE) ||
            (returned && !process_mode_buffer(returned,sizeof(*returned),TRUE))) return STATUS_ACCESS_VIOLATION;
        if ((ULONG_PTR)process>MAXDWORD && process!=GetCurrentProcess()) return STATUS_INVALID_HANDLE;
        NTSTATUS status=GuiRequest(NULL,GUI_PROCESS_HANDLE_COUNT,(ULONG_PTR)process,out);
        if (!status && returned) *returned=size;
        return status;
    }
    if (cls==ProcessTimes) {
        if ((ULONG_PTR)process>MAXDWORD && process!=GetCurrentProcess()) return STATUS_INVALID_HANDLE;
        if (returned) *returned=sizeof(KERNEL_USER_TIMES);
        if (size!=sizeof(KERNEL_USER_TIMES)) return STATUS_INFO_LENGTH_MISMATCH;
        if (!out) return STATUS_ACCESS_VIOLATION;
        return GuiRequest((HWND)process,GUI_THREAD_TIMES,1,out);
    }
    if (cls==ProcessImageFileName || cls==ProcessImageFileNameWin32) {
        struct process_image_name image;
        WCHAR *owned;
        NTSTATUS status=lookup_process_image(process,cls==ProcessImageFileName,&image,&owned);
        if (!status) status=write_process_string(&image,out,size,returned);
        if (owned) HeapFree(GetProcessHeap(),0,owned);
        return status;
    }
    if (process!=GetCurrentProcess()) {
        DWORD saved=GetLastError(),id=GetProcessId(process),error=GetLastError();
        SetLastError(saved);
        if (!id) return error==ERROR_ACCESS_DENIED ? STATUS_ACCESS_DENIED : STATUS_INVALID_HANDLE;
        if (id!=GetCurrentProcessId() && cls!=ProcessSessionInformation) return STATUS_NOT_SUPPORTED;
    }
    if (cls==ProcessExecuteFlags) {
        if (size!=sizeof(ULONG)) return STATUS_INFO_LENGTH_MISMATCH;
        if (!process_mode_buffer(out,size,TRUE) ||
            (returned && !process_mode_buffer(returned,sizeof(*returned),TRUE)))
            return STATUS_ACCESS_VIOLATION;
        /* Both guest CPUs require executable mappings and have no ATL
         * thunk emulation. Match our ProcessDEPPolicy mitigation query. */
        *(ULONG *)out=MEM_EXECUTE_OPTION_DISABLE | MEM_EXECUTE_OPTION_DISABLE_THUNK_EMULATION |
                      MEM_EXECUTE_OPTION_PERMANENT;
        if (returned) *returned=size;
        return STATUS_SUCCESS;
    }
    if (cls==ProcessWow64Information) {
        /* This entry runs in the native image. The WoW64 thunk supplies
         * its own low PEB to a 32-bit caller. */
        if (size!=sizeof(ULONG_PTR)) return STATUS_INFO_LENGTH_MISMATCH;
        if (!process_mode_buffer(out,size,TRUE) ||
            (returned && !process_mode_buffer(returned,sizeof(*returned),TRUE)))
            return STATUS_ACCESS_VIOLATION;
        *(ULONG_PTR *)out=0;
        if (returned) *returned=size;
        return STATUS_SUCCESS;
    }
    if (cls==ProcessDefaultHardErrorMode) {
        if (size!=sizeof(UINT)) return STATUS_INFO_LENGTH_MISMATCH;
        if (!process_mode_buffer(out,size,TRUE) ||
            (returned && !process_mode_buffer(returned,sizeof(*returned),TRUE)))
            return STATUS_ACCESS_VIOLATION;
        const UINT mode=GetErrorMode();
        registry_copy(out,&mode,sizeof(mode));
        if (returned) *returned=sizeof(mode);
        return STATUS_SUCCESS;
    }
    /* Every process known to this guest server shares one desktop session.
     * GetProcessId above still checks the handle and query access. */
    if (cls==ProcessSessionInformation) {
        if (returned) *returned=sizeof(DWORD);
        if (size!=sizeof(DWORD)) return STATUS_INFO_LENGTH_MISMATCH;
        if (!out) return STATUS_ACCESS_VIOLATION;
        *(DWORD *)out=NtCurrentTeb()->Peb->SessionId;
        return STATUS_SUCCESS;
    }
    const RTL_USER_PROCESS_PARAMETERS *params=NtCurrentTeb()->Peb->ProcessParameters;
    if (cls==ProcessCommandLineInformation) {
        struct process_image_name command;
        NTSTATUS status=process_image_name(&command,&params->CommandLine,FALSE);
        return status ? status : write_process_string(&command,out,size,returned);
    }
    if (cls!=ProcessWindowInformation) return STATUS_INVALID_INFO_CLASS;
    const UNICODE_STRING *text=&params->WindowTitle;
    struct window_info { ULONG flags; USHORT length; WCHAR title[1]; };
    ULONG needed=FIELD_OFFSET(struct window_info,title)+text->Length;
    if (returned) *returned=needed;
    if (size<needed) return STATUS_INFO_LENGTH_MISMATCH;
    if (!out) return STATUS_ACCESS_VIOLATION;
    struct window_info *window=out;
    window->flags=params->dwFlags;
    window->length=text->Length;
    if (text->Length) registry_copy(window->title,text->Buffer,text->Length);
    return STATUS_SUCCESS;
}

/* Wine kernelbase/debug.c, QueryFullProcessImageNameW. */
BOOL WINAPI QueryFullProcessImageNameW(HANDLE process,DWORD flags,WCHAR *name,DWORD *size)
{
    if ((flags & ~PROCESS_NAME_NATIVE) || !size || !name) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD error=GetLastError();
    struct process_image_name image;
    WCHAR *owned;
    NTSTATUS status=lookup_process_image(process,flags & PROCESS_NAME_NATIVE,&image,&owned);
    if (!status) {
        if (image.prefix+image.length>=*size) status=STATUS_BUFFER_TOO_SMALL;
        else {
            copy_process_name(name,&image);
            *size=image.prefix+image.length;
        }
    }
    if (owned) HeapFree(GetProcessHeap(),0,owned);
    SetLastError(status ? RtlNtStatusToDosError(status) : error);
    return !status;
}

BOOL WINAPI QueryFullProcessImageNameA(HANDLE process,DWORD flags,char *name,DWORD *size)
{
    if ((flags & ~PROCESS_NAME_NATIVE) || !size || !name) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    /* Allow for the longest counted guest path plus its device prefix.
     * The caller's capacity is in bytes and can be as large as MAXDWORD. */
    DWORD error=GetLastError(),length=IMAGE_PATH_CHARS+IMAGE_DEVICE_CHARS;
    WCHAR *wide=HeapAlloc(GetProcessHeap(),0,length*sizeof(WCHAR));
    if (!wide) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    BOOL ok=QueryFullProcessImageNameW(process,flags,wide,&length);
    if (ok) {
        int bytes=WideCharToMultiByte(CP_ACP,0,wide,-1,NULL,0,NULL,NULL);
        if (!bytes) ok=FALSE;
        else if ((DWORD)bytes>*size) { SetLastError(ERROR_INSUFFICIENT_BUFFER); ok=FALSE; }
        else if (!WideCharToMultiByte(CP_ACP,0,wide,-1,name,bytes,NULL,NULL)) ok=FALSE;
        else *size=bytes-1;
    }
    if (!ok) error=GetLastError();
    HeapFree(GetProcessHeap(),0,wide);
    SetLastError(error);
    return ok;
}

/* For loaded PE images use the same native volume names as
 * QueryFullProcessImageNameW(PROCESS_NAME_NATIVE). Anonymous allocations
 * and views without a retained file name cannot supply a section name. */
DWORD WINAPI K32GetMappedFileNameW(HANDLE process,void *address,WCHAR *output,DWORD size)
{
    if (!output || !size) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if (process!=GetCurrentProcess()) {
        DWORD pid=GetProcessId(process);
        if (!pid) return 0;
        if (pid!=GetCurrentProcessId()) { SetLastError(ERROR_NOT_SUPPORTED); return 0; }
    }
    void *base=NULL;
    if (!address || !RtlPcToFileHeader(address,&base)) {
        SetLastError(ERROR_FILE_INVALID);
        return 0;
    }
    WCHAR path[MAX_PATH];
    DWORD chars=GetModuleFileNameW(base,path,ARRAY_SIZE(path));
    if (!chars || chars>=ARRAY_SIZE(path)) return 0;
    UNICODE_STRING name={chars*sizeof(WCHAR),sizeof(path),path};
    struct process_image_name image;
    if (!set_ntstatus(process_image_name(&image,&name,TRUE))) return 0;
    DWORD length=image.prefix+image.length;
    if (length>=size) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        image.prefix=min(image.prefix,size-1);
        image.length=size-1-image.prefix;
    }
    copy_process_name(output,&image);
    return length;
}

DWORD WINAPI K32GetModuleFileNameExW(HANDLE process,HMODULE module,WCHAR *output,DWORD size)
{
    if (!size) return 0;
    if (process!=GetCurrentProcess()) {
        if (!process || (ULONG_PTR)process>MAXDWORD) {
            SetLastError(ERROR_INVALID_HANDLE);
            return 0;
        }
        if (!module) {
            /* Wine queries the server's main image name for a NULL module. */
            DWORD result=GuiRequest((HWND)process,GUI_PROCESS_IMAGE_NAME,size,(unsigned *)output);
            if (!(result&0x80000000)) return result;
            SetLastError(RtlNtStatusToDosError(result));
            return 0;
        }
        DWORD pid=GetProcessId(process);
        if (!pid) return 0;
        if (pid!=GetCurrentProcessId()) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return 0;
        }
    }
    DWORD error=GetLastError();
    DWORD length=GetModuleFileNameW(module,output,size);
    if (length) SetLastError(error);
    return length;
}

static void message_move(void *destination, const void *source, SIZE_T size)
{
    BYTE *out = destination;
    const BYTE *in = source;
    if ((ULONG_PTR)out <= (ULONG_PTR)in) registry_copy(out,in,size);
    else while (size) {
        --size;
        out[size] = in[size];
    }
}

/* Wine's in-process NtReadVirtualMemory branch uses memmove under SEH.
 * Probe each guest region up front. The compact runtime only copies data
 * inside the caller and never changes a page's protection for a copy. */
static BOOL local_data_range(const void *base,SIZE_T size,BOOL write)
{
    ULONG_PTR address=(ULONG_PTR)base;
    if (size>~(ULONG_PTR)0-address) return FALSE;
    while (size) {
        MEMORY_BASIC_INFORMATION info;
        if (!VirtualQuery((const void *)address,&info,sizeof(info)) || info.State!=MEM_COMMIT ||
            (info.Protect & PAGE_GUARD)) return FALSE;
        DWORD mode=info.Protect & 0xff;
        if (mode!=PAGE_READWRITE && mode!=PAGE_WRITECOPY &&
            (write || (mode!=PAGE_READONLY && mode!=PAGE_EXECUTE_READ &&
                       mode!=PAGE_EXECUTE_READWRITE && mode!=PAGE_EXECUTE_WRITECOPY))) return FALSE;
        SIZE_T offset=address-(ULONG_PTR)info.BaseAddress;
        if (offset>=info.RegionSize) return FALSE;
        SIZE_T part=min(size,info.RegionSize-offset);
        address+=part;
        size-=part;
    }
    return TRUE;
}

/* Execute already materializes file views and committed pages in Wasm.
 * There is no disk page-in to schedule for a valid prefetch hint. */
NTSTATUS WINAPI execute_NtSetInformationVirtualMemory(HANDLE process,VIRTUAL_MEMORY_INFORMATION_CLASS kind,
    ULONG_PTR count,PMEMORY_RANGE_ENTRY ranges,void *data,ULONG size)
{
    if (kind!=VmPrefetchInformation) return STATUS_NOT_SUPPORTED;
    if (!data) return STATUS_INVALID_PARAMETER_5;
    if (size!=sizeof(ULONG)) return STATUS_INVALID_PARAMETER_6;
    if (!count) return STATUS_INVALID_PARAMETER_3;
    if (process!=GetCurrentProcess()) return STATUS_NOT_SUPPORTED;
    if (count>~(SIZE_T)0/sizeof(*ranges) || !local_data_range(ranges,count*sizeof(*ranges),FALSE) ||
        !local_data_range(data,size,FALSE)) return STATUS_ACCESS_VIOLATION;
    if (*(const ULONG *)data) return STATUS_INVALID_PARAMETER_5;
    for (ULONG_PTR i=0;i<count;i++) if (!ranges[i].NumberOfBytes) return STATUS_INVALID_PARAMETER_4;
    return STATUS_SUCCESS;
}

/* The server creates objects with its default security and does not
 * persist custom descriptors. Reject updates without changing access. */
static NTSTATUS guest_set_object_security(HANDLE handle,SECURITY_INFORMATION info,PSECURITY_DESCRIPTOR sd)
{
    if (!local_data_range(sd,sizeof(SECURITY_DESCRIPTOR_RELATIVE),FALSE)) return STATUS_ACCESS_VIOLATION;
    if (!RtlValidSecurityDescriptor(sd)) return STATUS_INVALID_SECURITY_DESCR;
    if (!(((SECURITY_DESCRIPTOR *)sd)->Control & SE_SELF_RELATIVE) &&
        !local_data_range(sd,sizeof(SECURITY_DESCRIPTOR),FALSE)) return STATUS_ACCESS_VIOLATION;
    PSID sid;
    BOOLEAN defaulted;
    if ((info & OWNER_SECURITY_INFORMATION) &&
        (RtlGetOwnerSecurityDescriptor(sd,&sid,&defaulted) || !sid)) return STATUS_INVALID_SECURITY_DESCR;
    if ((info & GROUP_SECURITY_INFORMATION) &&
        (RtlGetGroupSecurityDescriptor(sd,&sid,&defaulted) || !sid)) return STATUS_INVALID_SECURITY_DESCR;
    DWORD flags;
    if (handle!=GetCurrentProcess() && handle!=GetCurrentThread() && !GetHandleInformation(handle,&flags))
        return STATUS_INVALID_HANDLE;
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS child_memory_copy(HANDLE process,unsigned op,const void *address,void *local,
                                  SIZE_T size,SIZE_T *copied)
{
    if (copied && !local_data_range(copied,sizeof(*copied),TRUE)) return STATUS_ACCESS_VIOLATION;
    ULONG_PTR args[]={(ULONG_PTR)address,(ULONG_PTR)local,size};
    NTSTATUS status=process ? GuiRequest((HWND)process,GUI_PROCESS_MEMORY,op,(unsigned *)args) : STATUS_INVALID_HANDLE;
    if (copied) *copied=status ? 0 : size;
    return status;
}

static NTSTATUS guest_read_memory(HANDLE process,const void *source,void *dest,SIZE_T size,SIZE_T *copied)
{
    NTSTATUS status=STATUS_SUCCESS;
    if (process!=GetCurrentProcess()) return child_memory_copy(process,CHILD_READ,source,dest,size,copied);
    if (copied && !local_data_range(copied,sizeof(*copied),TRUE)) return STATUS_ACCESS_VIOLATION;
    if (!local_data_range(dest,size,TRUE)) status=STATUS_ACCESS_VIOLATION;
    else if (!local_data_range(source,size,FALSE)) status=STATUS_PARTIAL_COPY;
    else message_move(dest,source,size);
    if (copied) *copied=status ? 0 : size;
    return status;
}

NTSTATUS WINAPI execute_NtReadVirtualMemory(HANDLE process,const void *source,void *dest,SIZE_T size,SIZE_T *copied)
{
    return guest_read_memory(process,source,dest,size,copied);
}

BOOL WINAPI WriteProcessMemory(HANDLE process,void *dest,const void *source,SIZE_T size,SIZE_T *copied)
{
    if (process!=GetCurrentProcess())
        return set_ntstatus(child_memory_copy(process,CHILD_WRITE,dest,(void *)source,size,copied));
    return set_ntstatus(guest_read_memory(process,source,dest,size,copied));
}

__declspec(dllimport) int __cdecl _vsnwprintf(WCHAR *,size_t,const WCHAR *,va_list);
static int message_snwprintf(WCHAR *output,size_t capacity,size_t count,const WCHAR *format,...)
{
    va_list args;
    if (!capacity || count>=capacity) return -1;
    va_start(args,format);
    int result = _vsnwprintf(output,capacity,format,args);
    va_end(args);
    if (result<0 || (size_t)result>count) {
        output[capacity-1] = 0;
        return -1;
    }
    return result;
}

#include "format-message.h"

/* The compact guest exposes the NT behavior of these APIs. */
static BOOL is_version_nt(void) { return TRUE; }

static NTSTATUS BaseGetNamedObjectDirectory(HANDLE *output)
{
    static HANDLE directory;
    HANDLE handle = InterlockedCompareExchangePointer(&directory, NULL, NULL);
    if (!handle)
    {
        UNICODE_STRING name;
        OBJECT_ATTRIBUTES attr;
        RtlInitUnicodeString(&name, L"\\BaseNamedObjects");
        InitializeObjectAttributes(&attr, &name, 0, NULL, NULL);
        NTSTATUS status = NtOpenDirectoryObject(&handle, DIRECTORY_CREATE_OBJECT | DIRECTORY_TRAVERSE, &attr);
        if (status) return status;
        HANDLE existing = InterlockedCompareExchangePointer(&directory, handle, NULL);
        if (existing)
        {
            CloseHandle(handle);
            handle = existing;
        }
    }
    *output = handle;
    return STATUS_SUCCESS;
}

NTSTATUS WINAPI BaseFormatObjectAttributes(OBJECT_ATTRIBUTES *attributes,const SECURITY_ATTRIBUTES *security,
                                            UNICODE_STRING *name,OBJECT_ATTRIBUTES **output)
{
    if (!output) return STATUS_INVALID_PARAMETER;
    *output=NULL;
    if (!security && !name) return STATUS_SUCCESS;
    if (!attributes) return STATUS_INVALID_PARAMETER;

    HANDLE root=NULL;
    ULONG flags=security && security->bInheritHandle ? OBJ_INHERIT : 0;
    if (name) {
        NTSTATUS status=BaseGetNamedObjectDirectory(&root);
        if (status) return status;
        flags|=OBJ_OPENIF;
    }
    InitializeObjectAttributes(attributes,name,flags,root,security ? security->lpSecurityDescriptor : NULL);
    *output=attributes;
    return STATUS_SUCCESS;
}

static int file_name_WtoA(const WCHAR *input, int length, char *output, int capacity)
{
    if (!output && length>0) return WideCharToMultiByte(CP_ACP,0,input,length,NULL,0,NULL,NULL);
    if (length==-1) {
        if (!output || capacity<=0)
            return WideCharToMultiByte(CP_ACP,0,input,-1,NULL,0,NULL,NULL);
        int bytes=file_name_WtoA(input,guest_wide_length(input),output,capacity-1);
        output[bytes]=0;
        return bytes+1;
    }
    /* Convert on character boundaries when the ANSI representation truncates. */
    while (length > 0)
    {
        int count = WideCharToMultiByte(CP_ACP, 0, input, length, NULL, 0, NULL, NULL);
        if (!count) return 0;
        if (count <= capacity)
            return WideCharToMultiByte(CP_ACP, 0, input, length, output, capacity, NULL, NULL);
        --length;
    }
    return 0;
}

static WCHAR *file_name_AtoW(const char *input, BOOL allocate)
{
    int count = MultiByteToWideChar(CP_ACP, 0, input, -1, NULL, 0);
    if (!count) return NULL;
    WCHAR *output = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)count * sizeof(*output));
    if (!output)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    if (MultiByteToWideChar(CP_ACP, 0, input, -1, output, count)) return output;
    HeapFree(GetProcessHeap(), 0, output);
    return NULL;
}

/* Keep the Unicode lookup in Wine's process environment. Measure the
 * converted bytes before writing, including the terminator on short reads. */
DWORD WINAPI GetEnvironmentVariableA(const char *name,char *value,DWORD capacity)
{
    WCHAR *key=file_name_AtoW(name,TRUE);
    if (!key) return 0;
    DWORD result=0, error=GetLastError();
    WCHAR *text=NULL;
    DWORD count=GetEnvironmentVariableW(key,NULL,0);
    if (!count) error=GetLastError();
    while (count) {
        text=HeapAlloc(GetProcessHeap(),0,(SIZE_T)count*sizeof(*text));
        if (!text) { error=ERROR_NOT_ENOUGH_MEMORY; break; }
        SetLastError(ERROR_SUCCESS);
        DWORD length=GetEnvironmentVariableW(key,text,count);
        if (!length && GetLastError()) { error=GetLastError(); break; }
        if (length>=count) {
            HeapFree(GetProcessHeap(),0,text);
            text=NULL;
            count=length;
            continue;
        }
        DWORD bytes=WideCharToMultiByte(CP_ACP,0,text,length+1,NULL,0,NULL,NULL);
        if (!bytes) error=GetLastError();
        else if (bytes>capacity) result=bytes;
        else if (!value) error=ERROR_INVALID_PARAMETER;
        else if (!WideCharToMultiByte(CP_ACP,0,text,length+1,value,bytes,NULL,NULL)) error=GetLastError();
        else { result=bytes-1; if (!result) error=ERROR_SUCCESS; }
        break;
    }
    if (text) HeapFree(GetProcessHeap(),0,text);
    HeapFree(GetProcessHeap(),0,key);
    SetLastError(error);
    return result;
}

static DWORD registry_ansi_size(const WCHAR *text,DWORD bytes)
{
    return bytes>=sizeof(WCHAR) ? WideCharToMultiByte(CP_ACP,0,text,bytes/sizeof(WCHAR),NULL,0,NULL,NULL) : 0;
}

static void registry_ansi_copy(char *output,DWORD capacity,const WCHAR *text,DWORD bytes)
{
    if (capacity) WideCharToMultiByte(CP_ACP,0,text,bytes/sizeof(WCHAR),output,capacity,NULL,NULL);
}

NTSTATUS WINAPI ExecuteGuestAllocateVirtualMemory(HANDLE,void **,ULONG_PTR,SIZE_T *,ULONG,ULONG);
NTSTATUS WINAPI ExecuteGuestFreeVirtualMemory(HANDLE,void **,SIZE_T *,ULONG);
NTSTATUS WINAPI ExecuteGuestOpenEvent(HANDLE *,ACCESS_MASK,const OBJECT_ATTRIBUTES *);
NTSTATUS WINAPI ExecuteGuestWaitSingle(HANDLE,BOOLEAN,const LARGE_INTEGER *);
NTSTATUS WINAPI ExecuteGuestWaitMultiple(DWORD,const HANDLE *,WAIT_TYPE,BOOLEAN,const LARGE_INTEGER *);
#define NtAllocateVirtualMemory ExecuteGuestAllocateVirtualMemory
#define NtFreeVirtualMemory ExecuteGuestFreeVirtualMemory
#define NtOpenEvent ExecuteGuestOpenEvent
#define NtWaitForMultipleObjects ExecuteGuestWaitMultiple
/* The token broker exposes explicit guest handles. Query the thread first,
 * and fall back to the process only when there is no thread token. */
static NTSTATUS guest_effective_info(TOKEN_INFORMATION_CLASS kind,void *buffer,ULONG size,ULONG *needed)
{
    HANDLE token;
    NTSTATUS status=NtOpenThreadToken(GetCurrentThread(),TOKEN_QUERY,TRUE,&token);
    if (status==STATUS_NO_TOKEN)
        status=NtOpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token);
    if (status) return status;
    status=NtQueryInformationToken(token,kind,buffer,size,needed);
    NtClose(token);
    return status;
}

static NTSTATUS guest_effective_user(void *buffer,ULONG size,ULONG *needed)
{
    return guest_effective_info(TokenUser,buffer,size,needed);
}

static unsigned guest_sid_field(WCHAR *out,DWORD number)
{
    WCHAR digits[10];
    unsigned n=0;
    do { digits[n++]=L'0'+number%10; number/=10; } while (number);
    out[0]=L'-';
    for (unsigned i=0;i<n;i++) out[i+1]=digits[n-i-1];
    return n+1;
}

/* The virtual filesystem has a single owning guest account and no stored
 * ACLs. Use an owner ACE, not a NULL DACL, so AccessCheck also evaluates
 * restricted tokens. The filesystem provider still decides every real I/O. */
#define GUEST_FILE_SD_SIZE (sizeof(SECURITY_DESCRIPTOR_RELATIVE)+3*SECURITY_MAX_SID_SIZE+ \
                            sizeof(ACL)+FIELD_OFFSET(ACCESS_ALLOWED_ACE,SidStart))
static NTSTATUS guest_object_descriptor(BOOL file,SECURITY_INFORMATION requested,
                                        PSECURITY_DESCRIPTOR descriptor,ULONG capacity,ULONG *needed)
{
    SECURITY_INFORMATION supported=OWNER_SECURITY_INFORMATION;
    if (file) supported|=GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION;
    if (requested & ~supported) return STATUS_NOT_SUPPORTED;
    union { TOKEN_USER user; BYTE data[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE]; } owner;
    union { TOKEN_PRIMARY_GROUP group; BYTE data[sizeof(TOKEN_PRIMARY_GROUP)+SECURITY_MAX_SID_SIZE]; } group;
    ULONG size=sizeof(SECURITY_DESCRIPTOR_RELATIVE),len,owner_len=0,group_len=0,acl_len=0;
    SECURITY_DESCRIPTOR_RELATIVE sd={SECURITY_DESCRIPTOR_REVISION,0,SE_SELF_RELATIVE};
    if (requested & (OWNER_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION)) {
        NTSTATUS status=guest_effective_user(&owner,sizeof(owner),&len);
        if (status) return status;
        owner_len=RtlLengthSid(owner.user.User.Sid);
        if (requested & OWNER_SECURITY_INFORMATION) {
            sd.Owner=size;
            size+=owner_len;
        }
    }
    if (requested & GROUP_SECURITY_INFORMATION) {
        NTSTATUS status=guest_effective_info(TokenPrimaryGroup,&group,sizeof(group),&len);
        if (status) return status;
        group_len=RtlLengthSid(group.group.PrimaryGroup);
        sd.Group=size;
        size+=group_len;
    }
    if (requested & DACL_SECURITY_INFORMATION) {
        sd.Control|=SE_DACL_PRESENT;
        sd.Dacl=size;
        acl_len=sizeof(ACL)+FIELD_OFFSET(ACCESS_ALLOWED_ACE,SidStart)+owner_len;
        size+=acl_len;
    }
    *needed=size;
    if (capacity<size) return STATUS_BUFFER_TOO_SMALL;
    if (!descriptor) return STATUS_INVALID_PARAMETER;
    if (sd.Owner) memcpy((BYTE *)descriptor+sd.Owner,owner.user.User.Sid,owner_len);
    if (sd.Group) memcpy((BYTE *)descriptor+sd.Group,group.group.PrimaryGroup,group_len);
    if (sd.Dacl) {
        ACL *acl=(ACL *)((BYTE *)descriptor+sd.Dacl);
        NTSTATUS status=RtlCreateAcl(acl,acl_len,ACL_REVISION);
        if (status) return status;
        status=RtlAddAccessAllowedAce(acl,ACL_REVISION,FILE_ALL_ACCESS,owner.user.User.Sid);
        if (status) return status;
    }
    memcpy(descriptor,&sd,sizeof(sd));
    return STATUS_SUCCESS;
}

BOOL WINAPI execute_GetFileSecurityW(LPCWSTR path,SECURITY_INFORMATION requested,
                                     PSECURITY_DESCRIPTOR descriptor,DWORD capacity,DWORD *needed)
{
    if (!path || !needed) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES) return FALSE;
    return set_ntstatus(guest_object_descriptor(TRUE,requested,descriptor,capacity,needed));
}

NTSTATUS WINAPI execute_NtQuerySecurityObject(HANDLE handle,SECURITY_INFORMATION requested,
                                              PSECURITY_DESCRIPTOR descriptor,ULONG size,ULONG *needed)
{
    if (!needed || !local_data_range(needed,sizeof(*needed),TRUE)) return STATUS_ACCESS_VIOLATION;
    DWORD flags;
    if (handle!=GetCurrentProcess() && handle!=GetCurrentThread() && !GetHandleInformation(handle,&flags))
        return STATUS_INVALID_HANDLE;
    if (size && !local_data_range(descriptor,size,TRUE)) return STATUS_ACCESS_VIOLATION;
    BOOL file=FALSE;
    if (requested & (GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION)) {
        IO_STATUS_BLOCK io;
        FILE_STANDARD_INFORMATION info;
        file=!NtQueryInformationFile(handle,&io,&info,sizeof(info),FileStandardInformation);
    }
    return guest_object_descriptor(file,requested,descriptor,size,needed);
}

NTSTATUS WINAPI execute_NtQuerySecurityAttributesToken(HANDLE token,const UNICODE_STRING *names,ULONG count,
                                                      void *out,ULONG size,ULONG *needed)
{
    /* No guest token carries resource claims. Check TOKEN_QUERY before
     * returning the versioned, empty TOKEN_SECURITY_ATTRIBUTES_INFORMATION. */
    struct { USHORT version,reserved; ULONG count; void *entries; } attributes={1};
    TOKEN_TYPE type;
    ULONG used;
    NTSTATUS status=NtQueryInformationToken(token,TokenType,&type,sizeof(type),&used);
    if (status) return status;
    if (count && !names) return STATUS_INVALID_PARAMETER;
    if (!needed || !local_data_range(needed,sizeof(*needed),TRUE)) return STATUS_ACCESS_VIOLATION;
    *needed=sizeof(attributes);
    if (size<sizeof(attributes)) return STATUS_BUFFER_TOO_SMALL;
    if (!out || !local_data_range(out,sizeof(attributes),TRUE)) return STATUS_ACCESS_VIOLATION;
    memcpy(out,&attributes,sizeof(attributes));
    return STATUS_SUCCESS;
}

NTSTATUS WINAPI execute_NtQueryEaFile(HANDLE file,IO_STATUS_BLOCK *io,void *buffer,ULONG length,
                                      BOOLEAN single,void *list,ULONG list_length,ULONG *index,BOOLEAN restart)
{
    IO_STATUS_BLOCK result;
    FILE_STANDARD_INFORMATION info;
    if (!io || !local_data_range(io,sizeof(*io),TRUE)) return STATUS_ACCESS_VIOLATION;
    NTSTATUS status=NtQueryInformationFile(file,&result,&info,sizeof(info),FileStandardInformation);
    if (!status) status=STATUS_NO_EAS_ON_FILE;
    io->Information=0;
    io->Status=status;
    return status;
}

NTSTATUS CDECL execute_RtlInitializeSidEx(PSID sid,SID_IDENTIFIER_AUTHORITY *authority,unsigned count,...)
{
    if (!sid || !authority || count>SID_MAX_SUB_AUTHORITIES) return STATUS_INVALID_PARAMETER;
    NTSTATUS status=RtlInitializeSid(sid,authority,count);
    if (status) return status;
    va_list args;
    va_start(args,count);
    for (unsigned i=0;i<count;i++) ((SID *)sid)->SubAuthority[i]=va_arg(args,ULONG);
    va_end(args);
    return STATUS_SUCCESS;
}

static const WCHAR *guest_volume_chr(const WCHAR *,WCHAR);
BOOL WINAPI GetDiskFreeSpaceW(const WCHAR *root,DWORD *sectors,DWORD *bytes,DWORD *free,DWORD *total)
{
    ULARGE_INTEGER available,capacity;
    if (!GetDiskFreeSpaceExW(root,&available,&capacity,NULL)) return FALSE;
    /* The same allocation unit is exposed by FileFsSizeInformation. */
    if (sectors) *sectors=8;
    if (bytes) *bytes=512;
    if (free) *free=min(available.QuadPart/4096,MAXDWORD);
    if (total) *total=min(capacity.QuadPart/4096,MAXDWORD);
    return TRUE;
}

/* A standalone guest may have no registry, even when the process
 * environment supplies a computer name. Use the token's account domain. */
static BOOL guest_computer_name(COMPUTER_NAME_FORMAT type,WCHAR *name,DWORD *len);

#include "evntprov.h"
__declspec(dllimport) ULONG WINAPI EtwEventWriteFull(REGHANDLE,PCEVENT_DESCRIPTOR,USHORT,LPCGUID,LPCGUID,ULONG,
                                                   PEVENT_DATA_DESCRIPTOR);
/* The console input name starts as the executable basename. Initialize it
 * once under the same console_section as the Wine getters and setters. */
static WCHAR input_exe[MAX_PATH+1];
static void default_input_exe(void)
{
    if (input_exe[0]) return;
    WCHAR local[MAX_PATH+1],*path=local;
    DWORD n=GetModuleFileNameW(NULL,path,ARRAY_SIZE(local));
    if (n>=ARRAY_SIZE(local)) {
        path=HeapAlloc(GetProcessHeap(),0,32767*sizeof(WCHAR));
        if (!path) return;
        n=GetModuleFileNameW(NULL,path,32767);
        if (n>=32767) n=0;
    }
    DWORD start=n;
    while (start && path[start-1]!='\\' && path[start-1]!='/') --start;
    if (n>start) lstrcpynW(input_exe,path+start,ARRAY_SIZE(input_exe));
    if (path!=local) HeapFree(GetProcessHeap(),0,path);
}

#include "wine-kernelbase-apis.inc"
#include "kernelbase-token-access.h"
#include "kernelbase-advapi.h"

/* Wine kernelbase/locale.c keeps an NLS key open. In Execute the connected
 * registry belongs to the launch. Open just the requested subkey per call. */
BOOL WINAPI IsValidLanguageGroup(LGRPID id,DWORD flags)
{
    WCHAR name[10],value[10];
    UNICODE_STRING key_name={0,sizeof(name),name};
    if (RtlIntegerToUnicodeString(id,16,&key_name)) return FALSE;
    HKEY key;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\Nls\\Language Groups",
                      0,KEY_QUERY_VALUE,&key)) return FALSE;
    DWORD type,bytes=sizeof(value);
    LSTATUS status=RegQueryValueExW(key,name,NULL,&type,(BYTE *)value,&bytes);
    RegCloseKey(key);
    if (status || type!=REG_SZ) return FALSE;
    if (flags&LGRPID_SUPPORTED) return TRUE;
    UNICODE_STRING text={bytes,sizeof(value),value};
    ULONG installed;
    return !RtlUnicodeStringToInteger(&text,10,&installed) && installed!=0;
}

BOOL WINAPI EnumSystemCodePagesW(CODEPAGE_ENUMPROCW proc,DWORD flags)
{
    if (!proc) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (flags!=CP_INSTALLED && flags!=CP_SUPPORTED) { SetLastError(ERROR_INVALID_FLAGS); return FALSE; }
    HKEY key;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\Nls\\CodePage",
                      0,KEY_QUERY_VALUE,&key)) { SetLastError(ERROR_BADDB); return FALSE; }
    LSTATUS status;
    for (DWORD index=0;;index++) {
        WCHAR name[12];
        DWORD length=ARRAY_SIZE(name),type;
        status=execute_RegEnumValueW(key,index,name,&length,NULL,&type,NULL,NULL);
        if (status==ERROR_MORE_DATA) continue;
        if (status) break;
        if (type!=REG_SZ || !length) continue;
        /* Exclude ACP, OEMCP and other non-numeric configuration entries. */
        DWORD i=0;
        while (i<length && name[i]>='0' && name[i]<='9') i++;
        if (i!=length) continue;
        UNICODE_STRING text={length*sizeof(WCHAR),sizeof(name),name};
        ULONG page;
        if (RtlUnicodeStringToInteger(&text,10,&page) || !page) continue;
        if (!proc(name)) break;
    }
    RegCloseKey(key);
    if (status && status!=ERROR_NO_MORE_ITEMS) { SetLastError(ERROR_BADDB); return FALSE; }
    return TRUE;
}

#include "kernelbase-account.h"
#include "kernelbase-container.h"
#undef NtWaitForMultipleObjects
#undef NtOpenEvent
#undef NtFreeVirtualMemory
#undef NtAllocateVirtualMemory

/* Keep Wine's ANSI conversion over the guest's existing Win32 registry
 * provider, which accepts both predefined hives and opened handles. */
static LSTATUS registry_wide_name(LPCSTR name,WCHAR **wide)
{
    *wide=NULL;
    if (!name) return ERROR_SUCCESS;
    const DWORD saved=GetLastError();
    *wide=file_name_AtoW(name,TRUE);
    const DWORD error=*wide ? ERROR_SUCCESS : GetLastError();
    SetLastError(saved);
    return error;
}

LSTATUS WINAPI execute_RegOpenKeyExA(HKEY key,LPCSTR name,DWORD options,REGSAM access,PHKEY result)
{
    if (!name || !*name) return RegOpenKeyExW(key,NULL,options,access,result);
    if (key==HKEY_CLASSES_ROOT && *name=='\\') ++name;
    WCHAR *wide;
    LSTATUS error=registry_wide_name(name,&wide);
    if (error) return error;
    error=RegOpenKeyExW(key,wide,options,access,result);
    HeapFree(GetProcessHeap(),0,wide);
    return error;
}

LSTATUS WINAPI execute_RegDeleteTreeA(HKEY key,LPCSTR name)
{
    WCHAR *wide;
    LSTATUS error=registry_wide_name(name,&wide);
    if (error) return error;
    error=execute_RegDeleteTreeW(key,wide);
    HeapFree(GetProcessHeap(),0,wide);
    return error;
}

LSTATUS WINAPI execute_RegDeleteKeyExA(HKEY key,LPCSTR name,REGSAM access,DWORD reserved)
{
    if (!name) return ERROR_INVALID_PARAMETER;
    WCHAR *wide;
    LSTATUS error=registry_wide_name(name,&wide);
    if (error) return error;
    error=execute_RegDeleteKeyExW(key,wide,access,reserved);
    HeapFree(GetProcessHeap(),0,wide);
    return error;
}

LSTATUS WINAPI execute_RegCreateKeyExA(HKEY key,LPCSTR name,DWORD reserved,LPSTR class_name,
                                        DWORD options,REGSAM access,SECURITY_ATTRIBUTES *attributes,
                                        PHKEY result,DWORD *disposition)
{
    if (!result) return ERROR_BADKEY;
    if (reserved) return ERROR_INVALID_PARAMETER;
    WCHAR *wide,*class_wide;
    LSTATUS error=registry_wide_name(name,&wide);
    if (error) return error;
    error=registry_wide_name(class_name,&class_wide);
    if (!error) {
        error=RegCreateKeyExW(key,wide,reserved,class_wide,options,access,attributes,result,disposition);
        HeapFree(GetProcessHeap(),0,class_wide);
    }
    HeapFree(GetProcessHeap(),0,wide);
    return error;
}

/* Validate the handle through the registry provider. Registry handles have
 * their own namespace and cannot go through GetHandleInformation. */
static LSTATUS registry_security_key(HKEY key)
{
    DWORD children;
    return execute_RegQueryInfoKeyW(key,NULL,NULL,NULL,&children,NULL,NULL,NULL,NULL,NULL,NULL,NULL);
}

LSTATUS WINAPI execute_RegGetKeySecurity(HKEY key,SECURITY_INFORMATION requested,
                                         PSECURITY_DESCRIPTOR descriptor,DWORD *size)
{
    if (!size) return ERROR_INVALID_PARAMETER;
    LSTATUS error=registry_security_key(key);
    if (error) return error;
    return RtlNtStatusToDosError(guest_object_descriptor(FALSE,requested,descriptor,*size,size));
}

LSTATUS WINAPI execute_RegSetKeySecurity(HKEY key,SECURITY_INFORMATION requested,
                                         PSECURITY_DESCRIPTOR descriptor)
{
    const DWORD mask=OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|
        DACL_SECURITY_INFORMATION|SACL_SECURITY_INFORMATION;
    if (!descriptor || !(requested&mask)) return ERROR_INVALID_PARAMETER;
    LSTATUS error=registry_security_key(key);
    /* Guest providers expose no operation that persists security changes. */
    return error ? error : ERROR_NOT_SUPPORTED;
}

LSTATUS WINAPI execute_RegNotifyChangeKeyValue(HKEY,BOOL,DWORD,HANDLE,BOOL);

/* A guest has no Group Policy service. Watch the application of policy
 * values in the appropriate guest hive, rearming before signaling the user. */
struct guest_policy_watch {
    struct guest_policy_watch *next;
    HKEY key;
    HANDLE target,signal,wait,identity;
};
static struct guest_policy_watch *policy_watches;
static RTL_SRWLOCK policy_watch_lock;

static LSTATUS watch_policy(struct guest_policy_watch *watch)
{
    return execute_RegNotifyChangeKeyValue(watch->key,TRUE,
        REG_NOTIFY_CHANGE_NAME|REG_NOTIFY_CHANGE_LAST_SET|0x10000000,watch->signal,TRUE);
}

static void CALLBACK policy_changed(void *data,BOOLEAN timeout)
{
    struct guest_policy_watch *watch=data;
    watch_policy(watch);
    SetEvent(watch->target);
}

static void close_policy_watch(struct guest_policy_watch *watch)
{
    if (watch->wait) UnregisterWaitEx(watch->wait,INVALID_HANDLE_VALUE);
    if (watch->key) RegCloseKey(watch->key);
    if (watch->signal) CloseHandle(watch->signal);
    if (watch->target) CloseHandle(watch->target);
    HeapFree(GetProcessHeap(),0,watch);
}

BOOL WINAPI execute_RegisterGPNotificationInternal(HANDLE event,BOOL machine)
{
    struct guest_policy_watch *watch=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*watch));
    if (!watch) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    watch->identity=event;
    DWORD error;
    if (!DuplicateHandle(GetCurrentProcess(),event,GetCurrentProcess(),&watch->target,
                         0,FALSE,DUPLICATE_SAME_ACCESS) ||
        !(watch->signal=CreateEventW(NULL,FALSE,FALSE,NULL))) {
        error=GetLastError();
        goto error;
    }
    error=RegOpenKeyExW(machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER,
                        L"Software\\Policies",0,KEY_NOTIFY,&watch->key);
    if (error) goto error;
    error=watch_policy(watch);
    if (error) goto error;
    if (!RegisterWaitForSingleObject(&watch->wait,watch->signal,policy_changed,watch,INFINITE,0)) {
        error=GetLastError();
        goto error;
    }
    RtlAcquireSRWLockExclusive(&policy_watch_lock);
    watch->next=policy_watches;
    policy_watches=watch;
    RtlReleaseSRWLockExclusive(&policy_watch_lock);
    return TRUE;
error:
    close_policy_watch(watch);
    SetLastError(error);
    return FALSE;
}

BOOL WINAPI execute_UnregisterGPNotificationInternal(HANDLE event)
{
    RtlAcquireSRWLockExclusive(&policy_watch_lock);
    struct guest_policy_watch **p=&policy_watches;
    while (*p && (*p)->identity!=event) p=&(*p)->next;
    struct guest_policy_watch *watch=*p;
    if (watch) *p=watch->next;
    RtlReleaseSRWLockExclusive(&policy_watch_lock);
    if (!watch) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    close_policy_watch(watch);
    return TRUE;
}

LSTATUS WINAPI execute_RegSetValueExA(HKEY key,LPCSTR name,DWORD reserved,DWORD type,
                                      const BYTE *data,DWORD count)
{
    if ((count && !data) || (is_string(type) && count>INT_MAX)) return ERROR_INVALID_PARAMETER;
    WCHAR *wide,*text=NULL;
    LSTATUS error=registry_wide_name(name,&wide);
    if (error) return error;
    DWORD saved=GetLastError();
    if (count && is_string(type)) {
        /* RegSetValueExW expects byte lengths. Preserve embedded NULs in
         * REG_MULTI_SZ rather than treating the input as one string. */
        int chars=MultiByteToWideChar(CP_ACP,0,(LPCSTR)data,count,NULL,0);
        if (!chars) { error=GetLastError(); goto done; }
        text=HeapAlloc(GetProcessHeap(),0,(SIZE_T)chars*sizeof(WCHAR));
        if (!text) { error=ERROR_NOT_ENOUGH_MEMORY; goto done; }
        if (!MultiByteToWideChar(CP_ACP,0,(LPCSTR)data,count,text,chars)) {
            error=GetLastError();
            goto done;
        }
        count=chars*sizeof(WCHAR);
        data=(const BYTE *)text;
    }
    error=RegSetValueExW(key,wide,reserved,type,data,count);
done:
    if (wide) HeapFree(GetProcessHeap(),0,wide);
    if (text) HeapFree(GetProcessHeap(),0,text);
    SetLastError(saved);
    return error;
}

LSTATUS WINAPI execute_RegQueryValueExA(HKEY key,LPCSTR name,DWORD *reserved,DWORD *type,BYTE *data,DWORD *count)
{
    if (reserved || (data && !count)) return ERROR_INVALID_PARAMETER;
    DWORD capacity=data ? *count : 0;
    if (!data && count) *count=0;
    if (type) *type=REG_NONE;

    WCHAR *wide;
    LSTATUS error=registry_wide_name(name,&wide);
    if (error) return error;
    DWORD needed=0,kind=REG_NONE;
    error=RegQueryValueExW(key,wide,NULL,&kind,NULL,&needed);
    BYTE *buffer=NULL;
    if (!error && (data || (count && is_string(kind))) && needed) {
        do {
            HeapFree(GetProcessHeap(),0,buffer);
            buffer=HeapAlloc(GetProcessHeap(),0,needed);
            if (!buffer) { error=ERROR_NOT_ENOUGH_MEMORY; break; }
            DWORD length=needed;
            error=RegQueryValueExW(key,wide,NULL,&kind,buffer,&needed);
            if (error==ERROR_MORE_DATA && needed<=length) break;
        } while (error==ERROR_MORE_DATA);
    }
    if (!error) {
        if (is_string(kind) && buffer && needed) {
            const DWORD wide_bytes=needed;
            needed=registry_ansi_size((WCHAR *)buffer,wide_bytes);
            if (data && needed && needed<=capacity) {
                registry_ansi_copy((char *)data,needed,(WCHAR *)buffer,wide_bytes);
                if (needed<capacity && data[needed-1]) data[needed]=0;
            }
        } else if (buffer && data && needed<=capacity) registry_copy(data,buffer,needed);
        if (type) *type=kind;
        if (count) *count=needed;
        if (data && needed>capacity) error=ERROR_MORE_DATA;
    }
    HeapFree(GetProcessHeap(),0,buffer);
    HeapFree(GetProcessHeap(),0,wide);
    return error;
}

BOOL WINAPI CheckTokenMembershipEx(HANDLE token,PSID sid,DWORD flags,BOOL *member)
{
    /* CTMF_INCLUDE_APPCONTAINER has no extra SIDs on a desktop token. */
    if (!member || (flags & ~1u) || !execute_IsValidSid(sid)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return execute_CheckTokenMembership(token,sid,member);
}
#include "kernelbase-search-path.h"
#include "kernelbase-dos-to-nt-path.h"
#include "kernelbase-volume.h"
#include "kernelbase-profile.h"

/* The native wait thunks share the Wine server queue with Win32 waits.
 * Sleeping waits on the running thread itself, matching SleepEx. */
NTSTATUS WINAPI execute_NtWaitForSingleObject(HANDLE object,BOOLEAN alertable,const LARGE_INTEGER *timeout)
{
    return ExecuteGuestWaitSingle(object,alertable,timeout);
}

NTSTATUS WINAPI execute_NtDelayExecution(BOOLEAN alertable,const LARGE_INTEGER *timeout)
{
    NTSTATUS status=execute_NtWaitForSingleObject(GetCurrentThread(),alertable,timeout);
    return status==STATUS_TIMEOUT ? STATUS_SUCCESS : status;
}

NTSTATUS WINAPI execute_NtDeviceIoControlFile(HANDLE file,HANDLE event,PIO_APC_ROUTINE apc,void *context,
        IO_STATUS_BLOCK *io,ULONG code,void *in,ULONG in_len,void *out,ULONG out_len)
{
    if (!io) return STATUS_ACCESS_VIOLATION;
    if (apc) return STATUS_NOT_SUPPORTED;
    DWORD saved=GetLastError(),done=0;
    NTSTATUS status=DeviceIoControl(file,code,in,in_len,out,out_len,&done,NULL) ?
        STATUS_SUCCESS : guest_device_error(GetLastError());
    io->Information=done;
    io->Status=status;
    if (event && !SetEvent(event)) status=STATUS_INVALID_HANDLE;
    SetLastError(saved);
    return status;
}

NTSTATUS WINAPI execute_NtLoadDriver(const UNICODE_STRING *key)
{
    if (!key || !key->Buffer || !key->Length || key->Length>key->MaximumLength || key->Length%sizeof(WCHAR))
        return STATUS_INVALID_PARAMETER;
    /* All guest tokens lack SeLoadDriverPrivilege. */
    return STATUS_PRIVILEGE_NOT_HELD;
}

BOOL WINAPI TerminateThread(HANDLE thread,DWORD code)
{
    if (thread==GetCurrentThread()) ExitThread(code);
    DWORD id=GetThreadId(thread);
    if (!id) return FALSE;
    if (id==GetCurrentThreadId()) ExitThread(code);
    /* The server currently has no safe forced unwind for a second worker. */
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

ULONG WINAPI execute_EventWriteEx(REGHANDLE handle,PCEVENT_DESCRIPTOR descriptor,ULONG64 filter,
                                   ULONG flags,LPCGUID activity,LPCGUID related,ULONG count,
                                   PEVENT_DATA_DESCRIPTOR data)
{
    /* Filtering applies only to enabled consumers. */
    return EtwEventWriteFull(handle,descriptor,0,activity,related,count,data);
}

BOOL WINAPI GetProcessAffinityMask(HANDLE process,DWORD_PTR *process_mask,DWORD_PTR *system_mask)
{
    if (process_mask && !GetProcessId(process)) return FALSE;
    if (process_mask || system_mask) {
        SYSTEM_INFO system;
        GetSystemInfo(&system);
        /* All guest processes may run on every configured guest processor. */
        if (process_mask) *process_mask=system.dwActiveProcessorMask;
        if (system_mask) *system_mask=system.dwActiveProcessorMask;
    }
    return TRUE;
}

BOOL WINAPI GetModuleHandleExW(DWORD flags, LPCWSTR name, HMODULE *module)
{
    const DWORD allowed = GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT |
                         GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS;
    const DWORD exclusive = GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!module)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *module = NULL;
    if ((flags & ~allowed) || (flags & exclusive) == exclusive)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    HMODULE handle;
    if (name && (flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS))
    {
        void *base;
        handle = RtlPcToFileHeader((void *)name, &base);
    }
    else handle = GetModuleHandleW(name);
    if (!handle)
    {
        SetLastError(ERROR_MOD_NOT_FOUND);
        return FALSE;
    }
    if (!(flags & GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT) &&
        !set_ntstatus(LdrAddRefDll(flags & GET_MODULE_HANDLE_EX_FLAG_PIN ? LDR_ADDREF_DLL_PIN : 0, handle)))
        return FALSE;
    *module = handle;
    return TRUE;
}

BOOL WINAPI GetModuleHandleExA(DWORD flags, LPCSTR name, HMODULE *module)
{
    if (!name || !module || (flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS))
        return GetModuleHandleExW(flags, (LPCWSTR)name, module);
    WCHAR *wide = file_name_AtoW(name, TRUE);
    if (!wide)
    {
        *module = NULL;
        return FALSE;
    }
    BOOL result = GetModuleHandleExW(flags, wide, module);
    HeapFree(GetProcessHeap(), 0, wide);
    return result;
}

HANDLE WINAPI CreateEventExW(SECURITY_ATTRIBUTES *sa, LPCWSTR name, DWORD flags, DWORD access)
{
    HANDLE result = NULL;
    UNICODE_STRING nameW;
    OBJECT_ATTRIBUTES attr;
    get_create_object_attributes(&attr, &nameW, sa, name);
    NTSTATUS status = NtCreateEvent(&result, access, &attr,
        flags & CREATE_EVENT_MANUAL_RESET ? NotificationEvent : SynchronizationEvent,
        !!(flags & CREATE_EVENT_INITIAL_SET));
    SetLastError(status == STATUS_OBJECT_NAME_EXISTS ? ERROR_ALREADY_EXISTS : RtlNtStatusToDosError(status));
    return result;
}

BOOL WINAPI UnmapViewOfFile(const void *address)
{
    return set_ntstatus(NtUnmapViewOfSection(GetCurrentProcess(), (void *)address));
}

BOOL WINAPI AreFileApisANSI(void)
{
    /* The compact Win32 file APIs always consume ACP input. */
    return TRUE;
}

ULONGLONG WINAPI ExecuteGuestGetTickCount64(void);

ULONGLONG WINAPI GetTickCount64(void) { return ExecuteGuestGetTickCount64(); }
DWORD WINAPI GetTickCount(void) { return GetTickCount64(); }

const WCHAR *kernelbase_system_root(void)
{
    return ((const KUSER_SHARED_DATA *)EXECUTE_SHARED_USER_DATA)->NtSystemRoot;
}

UINT WINAPI GetWindowsDirectoryW(WCHAR *buffer, UINT capacity)
{
    const WCHAR *root = kernelbase_system_root();
    UINT length = 0;
    while (root[length]) ++length;
    if (capacity <= length) return length + 1;
    if (!buffer)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    for (UINT i = 0; i <= length; ++i) buffer[i] = root[i];
    return length;
}

DWORD WINAPI ExecuteGuestOfferMemory(void *, SIZE_T, ULONG);

/* OFFER_PRIORITY in the Windows ABI is an enum with values 1 through 4. */
DWORD WINAPI OfferVirtualMemory(void *address, SIZE_T size, ULONG priority)
{
    if (priority < 1 || priority > 4)
        return ERROR_INVALID_PARAMETER;
    return ExecuteGuestOfferMemory(address,size,priority);
}

DWORD WINAPI ReclaimVirtualMemory(void *address, SIZE_T size)
{
    return ExecuteGuestOfferMemory(address,size,0);
}

/* The virtual platform reports a fixed memory budget. Represent its initial
 * pressure with a waitable manual-reset event, independent of host pressure. */
HANDLE WINAPI CreateMemoryResourceNotification(MEMORY_RESOURCE_NOTIFICATION_TYPE type)
{
    MEMORYSTATUSEX memory = { sizeof(memory) };
    if (type != LowMemoryResourceNotification && type != HighMemoryResourceNotification) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (!GlobalMemoryStatusEx(&memory)) return NULL;
    BOOL ready = type == LowMemoryResourceNotification ? memory.dwMemoryLoad >= 95 : memory.dwMemoryLoad < 90;
    return CreateEventW(NULL,TRUE,ready,NULL);
}

#include "kernelbase-vectored.h"

// Follow Wine's VirtualAllocFromApp protection check before guest allocation.
void *WINAPI VirtualAllocFromApp(void *addr, SIZE_T size, DWORD type, DWORD protect)
{
    if (protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    return VirtualAlloc(addr,size,type,protect);
}

/* The guest scheduler backs both layers. NT callers receive NTSTATUS and
 * keep their thread last-error value across the Win32 allocation adapters. */
static NTSTATUS threadpool_allocation_status(void *object,DWORD previous)
{
    DWORD error=GetLastError();
    SetLastError(previous);
    if (object) return STATUS_SUCCESS;
    if (error==ERROR_INVALID_PARAMETER) return STATUS_INVALID_PARAMETER;
    if (error==ERROR_NOT_SUPPORTED) return STATUS_NOT_SUPPORTED;
    return STATUS_NO_MEMORY;
}
NTSTATUS WINAPI ExecuteTpAllocPool(TP_POOL **out,void *reserved)
{
    if (!out) return STATUS_INVALID_PARAMETER;
    DWORD previous=GetLastError();
    *out=CreateThreadpool(reserved);
    return threadpool_allocation_status(*out,previous);
}
#define GUEST_TP_ALLOC(name,type) \
NTSTATUS WINAPI ExecuteTpAlloc##name(TP_##type **out,PTP_##type##_CALLBACK callback, \
                                     void *context,TP_CALLBACK_ENVIRON *environment) \
{ \
    if (!out) return STATUS_INVALID_PARAMETER; \
    DWORD previous=GetLastError(); \
    *out=CreateThreadpool##name(callback,context,environment); \
    return threadpool_allocation_status(*out,previous); \
}
GUEST_TP_ALLOC(Work,WORK)
GUEST_TP_ALLOC(Wait,WAIT)
GUEST_TP_ALLOC(Timer,TIMER)
#undef GUEST_TP_ALLOC

NTSTATUS WINAPI ExecuteTpSetPoolThreadBasePriority(TP_POOL *pool,LONG priority)
{
    /* The browser worker scheduler has no native thread priority control. */
    return priority==0 ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
}

/* A browser viewport has no integrated panel or physical diagonal. */
HRESULT WINAPI GetIntegratedDisplaySize(double *inches)
{
    if (!inches) return E_INVALIDARG;
    *inches=0;
    return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
}

/* Per-thread override in Wine's TEB. Guest files are fully materialized. */
char WINAPI ExecuteRtlQueryThreadPlaceholderCompatibilityMode(void)
{
    return NtCurrentTeb()->PlaceholderCompatibilityMode;
}

char WINAPI ExecuteRtlSetThreadPlaceholderCompatibilityMode(char mode)
{
    if ((unsigned char)mode>3) return -1;
    char previous=NtCurrentTeb()->PlaceholderCompatibilityMode;
    NtCurrentTeb()->PlaceholderCompatibilityMode=mode;
    return previous;
}

#include "kernelbase-rtl-platform.h"
#include "kernelbase-features.h"
