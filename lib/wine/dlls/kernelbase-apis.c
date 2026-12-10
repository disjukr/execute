/* Win32 adapters for Execute's compact Wine-backed kernel. */
#define _KERNEL32_
#define __fastfail execute_kernelbase_header_fastfail
#include "ntstatus.h"
#include "windef.h"
#include "winbase.h"
#include "winerror.h"
#include "winnls.h"
#include "winreg.h"
#define __WINESRC__
#include "winternl.h"
#undef __WINESRC__
#include "ddk/wdm.h"
#include "../../process/layout.h"
#undef __fastfail

#define DECLSPEC_HOTPATCH
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ERR(...) ((void)0)
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))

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

static void guest_system_time_to_local(const LARGE_INTEGER *system, LARGE_INTEGER *local)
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
    local->QuadPart = system->QuadPart - (LONGLONG)(((ULONGLONG)(ULONG)high << 32) | low);
}

static void guest_query_ui_language(LANGID *language)
{
    /* The same guest default feeds NtInitializeNlsFiles. This profile has
     * one UI language and no separate per-user UI language store. */
    *language = LANGIDFROMLCID(EXECUTE_DEFAULT_LCID);
}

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

static int file_name_WtoA(const WCHAR *input, int length, char *output, int capacity)
{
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

#include "wine-kernelbase-apis.inc"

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

UINT WINAPI GetWindowsDirectoryW(WCHAR *buffer, UINT capacity)
{
    const WCHAR *root = ((const KUSER_SHARED_DATA *)0x7ffe0000)->NtSystemRoot;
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
