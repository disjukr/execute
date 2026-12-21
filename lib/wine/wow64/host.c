/* Browser platform for the Wine wow64cpu transition and wow64win service table. */
#include <windows.h>
#include <aclapi.h>
#include <winternl.h>
#include <appmodel.h>
#include <evntprov.h>
#include "../dlls/advapi-handle.h"
#include <shlwapi.h>
#include <wtsapi32.h>
#include <stdint.h>
#include <stddef.h>
#include "win32-service.h"
#include "../../process/process-services.h"

__declspec(dllimport) void *WINAPI RtlGetCurrentPeb(void);
__declspec(dllimport) NTSTATUS WINAPI NtAllocateVirtualMemory(HANDLE,void **,ULONG_PTR,SIZE_T *,ULONG,ULONG);
__declspec(dllimport) NTSTATUS WINAPI NtFreeVirtualMemory(HANDLE,void **,SIZE_T *,ULONG);
__declspec(dllimport) NTSTATUS WINAPI NtProtectVirtualMemory(HANDLE,void **,SIZE_T *,ULONG,ULONG *);
__declspec(dllimport) NTSTATUS WINAPI NtUnmapViewOfSection(HANDLE,void *);
__declspec(dllimport) NTSTATUS WINAPI NtUnmapViewOfSectionEx(HANDLE,void *,ULONG);
__declspec(dllimport) NTSTATUS WINAPI NtGetWriteWatch(HANDLE,ULONG,void *,SIZE_T,void **,ULONG_PTR *,ULONG *);
__declspec(dllimport) NTSTATUS WINAPI NtResetWriteWatch(HANDLE,void *,SIZE_T);
#include "module-requests.h"
void InitWowTeb(void *,const void *,WOW64_CONTEXT *);
DWORD Wow64Module(DWORD,DWORD,DWORD,DWORD);
unsigned SurfaceOpen32(LPCWSTR,int,int,LPCWSTR,HMENU,DWORD,DWORD,HWND,int,int);
unsigned RegisterDisplayClass(LPCWSTR,WNDPROC);
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
void SurfacePresent(HWND,void *,SIZE_T);
__declspec(dllimport) HDC DisplayDC(HWND,int,int,HMENU);
__declspec(dllimport) HDC DisplayWindowDC(HWND);
__declspec(dllimport) void *DisplayBits(HDC);
__declspec(dllimport) HMENU DisplayFreeDC(HDC);

#define __ASM_NAME(name) name
#define __ASM_GLOBAL_FUNC(name,body) __asm__(".text\n.globl " #name "\n.seh_proc " #name "\n" #name ":\n" body "\n.seh_endproc\n");
UINT cs32_sel=0x23, ss32_sel=0x2b;
#include "cpu.inc"
/* Wine BTCpuProcessInit's thunk, linked read/execute in the low native image. */
__asm__(".section .text\n.globl bop\nbop:\n.byte 0xff,0x2d\n.long bop+6\n.long syscall_32to64\n.short 0x33\n.byte 0xff,0x2d\n.long bop+18\n.long unix_call_32to64\n.short 0x33"
        /* Private leaf gates at bop+24. Each four-byte entry returns
         * directly to the caller, with the guest CPU doing the stack
         * access and any stdcall argument cleanup in 32-bit mode. */
        "\n.globl leaf32\nleaf32:\n.byte 0xcc,0xc3,0x90,0x90"
        "\n.irp cleanup,4,8,12,16,20\n.byte 0xcc,0xc2,\\cleanup,0\n.endr\n");
extern const char bop[],leaf32[];
void BTCpuSimulate(void);

typedef struct { USHORT Length, MaximumLength; ULONG Buffer; } UNICODE_STRING32;
static ULONG get_ulong(UINT **args) { return *(*args)++; }
static void *get_ptr(UINT **args) { return ULongToPtr(*(*args)++); }
static HANDLE get_handle(UINT **args) { return LongToHandle(*(*args)++); }

static HWND NtUserCreateWindowEx(DWORD ex,UNICODE_STRING *cls,UNICODE_STRING *version,
        UNICODE_STRING *title,DWORD style,int x,int y,int width,int height,HWND parent,
        HMENU menu,HINSTANCE image,void *params,DWORD flags,HINSTANCE client,const WCHAR *name,BOOL ansi)
{
    if (!cls) return NULL;
    return ULongToHandle(SurfaceOpen32(title ? title->Buffer : NULL,width,height,cls->Buffer,menu,style,ex,parent,x,y));
}
typedef NTSTATUS (WINAPI *service)(UINT *);
typedef struct { service const *ServiceTable; unsigned ServiceLimit; } SYSTEM_SERVICE_TABLE;
static const SYSTEM_SERVICE_TABLE syscall_tables[4];
static NTSTATUS wow64_syscall(UINT *args,service fn) { return fn ? fn(args) : (NTSTATUS)0xc000001c; }
/* None of the registered thunks uses Wine's temporary argument allocator. */
static void free_temp_data(void) {}
#define ERR(...) ((void)0)
#define STATUS_INVALID_SYSTEM_SERVICE ((NTSTATUS)0xc000001c)
#include "dispatch.inc"

#define P(i) ULongToPtr(a[i])
#define H(i) ULongToHandle(a[i])
#define S(name) static NTSTATUS WINAPI svc_##name(UINT *a)
static ULONG ptr32(const void *p) { if ((UINT_PTR)p>UINT32_MAX) ExitProcess(ERROR_ARITHMETIC_OVERFLOW); return PtrToUlong(p); }
static HINSTANCE image;
S(ExitProcess) { ExitProcess(a[0]); }
S(TerminateProcess) { return TerminateProcess(LongToHandle((LONG)a[0]),a[1]); }
/* An absolute Wine timeout runs on the audio device's real clock. Keep the
 * wake event so reset/close and newly registered timers can interrupt it. */
S(GuestAudioWait) {
    LARGE_INTEGER end;
    GetSystemTimeAsFileTime((FILETIME *)&end);
    end.QuadPart+=(LONGLONG)a[1]*10000;
    return NtWaitForSingleObject(H(0),FALSE,&end);
}
S(HeapCreate) { return ptr32(HeapCreate(a[0],a[1],a[2])); }
S(HeapDestroy) { return HeapDestroy(H(0)); }

/* Limit new mappings to the guest's address space using the Wine VM
 * allocator. Preserve explicit addresses when committing reserved pages. */
static ULONG_PTR user_limit;
/* The mask used for NtAllocateVirtualMemory includes the last allocation
 * granule. Windows excludes it from the ordinary address-space walk. */
static ULONG_PTR maximum_address32(void) { return user_limit-0x10000; }
#include "system-information.h"
#ifndef STATUS_CONFLICTING_ADDRESSES
#define STATUS_CONFLICTING_ADDRESSES ((NTSTATUS)0xc0000018)
#endif
#define highest_user_address user_limit
#define default_zero_bits user_limit
#include "wine-virtual32.inc"
#undef highest_user_address
#undef default_zero_bits
S(NtAllocateVirtualMemory) {
    if (!a[1] || !a[3]) return STATUS_ACCESS_VIOLATION;
    return wow64_NtAllocateVirtualMemory(a);
}
S(NtFreeVirtualMemory) {
    if (!a[1] || !a[2]) return STATUS_ACCESS_VIOLATION;
    return wow64_NtFreeVirtualMemory(a);
}
S(NtProtectVirtualMemory) {
    if (!a[1] || !a[2] || !a[4]) return STATUS_ACCESS_VIOLATION;
    return wow64_NtProtectVirtualMemory(a);
}
S(NtUnmapViewOfSection) {
    return NtUnmapViewOfSection(LongToHandle((LONG)a[0]),P(1));
}
S(NtUnmapViewOfSectionEx) {
    return NtUnmapViewOfSectionEx(LongToHandle((LONG)a[0]),P(1),a[2]);
}
S(NtQuerySystemTime) { return NtQuerySystemTime(P(0)); }
S(NtResetWriteWatch) { return NtResetWriteWatch(LongToHandle((LONG)a[0]),P(1),a[2]); }
S(ResetWriteWatch) { return ResetWriteWatch(P(0),a[1]); }

/* Wine wow64/virtual.c, wow64_NtGetWriteWatch. Both the output vector and
 * the in/out count have pointer width. Bound temporary space by the number
 * of pages in the requested range, even if the caller supplies ULONG_MAX. */
static NTSTATUS query_write_watch32(HANDLE process,UINT *a)
{
    ULONG *addresses=P(3), *count=P(4);
    if (!count || !a[5]) return STATUS_ACCESS_VIOLATION;
    ULONG_PTR n=*count;
    if (!n || !a[2] || (a[0]&~WRITE_WATCH_FLAG_RESET)) return STATUS_INVALID_PARAMETER;
    if (!addresses) return STATUS_ACCESS_VIOLATION;
    const SIZE_T pages=(((SIZE_T)a[1]&4095)+a[2]+4095)/4096;
    if (n>pages) n=pages;
    void *local[32], **buffer=local;
    if (n>ARRAYSIZE(local) && !(buffer=HeapAlloc(GetProcessHeap(),0,n*sizeof(*buffer))))
        return STATUS_NO_MEMORY;
    NTSTATUS status=NtGetWriteWatch(process,a[0],P(1),a[2],buffer,&n,P(5));
    if (!status) {
        for (ULONG_PTR i=0;i<n;i++) addresses[i]=PtrToUlong(buffer[i]);
        *count=n;
    }
    if (buffer!=local) HeapFree(GetProcessHeap(),0,buffer);
    return status;
}
S(NtGetWriteWatch) { return query_write_watch32(LongToHandle((LONG)a[0]),a+1); }
S(GetWriteWatch) {
    NTSTATUS status=query_write_watch32(GetCurrentProcess(),a);
    if (!status) return 0;
    SetLastError(RtlNtStatusToDosError(status));
    return -1;
}
static DWORD virtual_alloc32(HANDLE process,UINT *a)
{
    void *base=P(0);
    SIZE_T size=a[1];
    if ((ULONG_PTR)base>user_limit || (base && size && size-1>user_limit-(ULONG_PTR)base)) {
        SetLastError(ERROR_INVALID_ADDRESS);
        return 0;
    }
    NTSTATUS status=NtAllocateVirtualMemory(process,&base,base ? 0 : user_limit,&size,a[2],a[3]);
    if (status) {
        SetLastError(RtlNtStatusToDosError(status));
        return 0;
    }
    return ptr32(base);
}
S(VirtualAlloc) { return virtual_alloc32(GetCurrentProcess(),a); }
S(VirtualAllocEx) { return virtual_alloc32(LongToHandle((LONG)a[0]),a+1); }
S(VirtualFree) { return VirtualFree(P(0),a[1],a[2]); }
S(VirtualFreeEx) { return VirtualFreeEx(LongToHandle((LONG)a[0]),P(1),a[2],a[3]); }
S(VirtualProtect) { return VirtualProtect(P(0),a[1],a[2],P(3)); }
S(VirtualProtectEx) { return VirtualProtectEx(LongToHandle((LONG)a[0]),P(1),a[2],a[3],P(4)); }
S(FlushInstructionCache) { return FlushInstructionCache(LongToHandle((LONG)a[0]),P(1),a[2]); }
static DWORD virtual_query32(HANDLE process,UINT *a)
{
    MEMORY_BASIC_INFORMATION native;
    MEMORY_BASIC_INFORMATION32 *out=P(1);
    if (a[0]>maximum_address32() || a[2]<sizeof(*out)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!out) { SetLastError(ERROR_NOACCESS); return 0; }
    if (!VirtualQueryEx(process,P(0),&native,sizeof(native))) return 0;
    /* Keep BaseAddress + RegionSize representable in a 32-bit pointer,
     * including the last MEM_FREE region in a large-address-aware image. */
    SIZE_T left=maximum_address32()-(ULONG_PTR)native.BaseAddress+1;
    *out=(MEMORY_BASIC_INFORMATION32){
        ptr32(native.BaseAddress),ptr32(native.AllocationBase),native.AllocationProtect,
        (DWORD)min(left,native.RegionSize),native.State,native.Protect,native.Type
    };
    return sizeof(*out);
}
S(VirtualQuery) { return virtual_query32(GetCurrentProcess(),a); }
S(VirtualQueryEx) { return virtual_query32(LongToHandle((LONG)a[0]),a+1); }
/* FILETIME, SYSTEMTIME and LARGE_INTEGER have the same layout in both
 * guests. Keep the timing source shared with the native scheduler. */
S(GetCurrentProcess) { return HandleToLong(GetCurrentProcess()); }
S(GetCurrentThread) { return HandleToLong(GetCurrentThread()); }
S(GetSystemTimeAsFileTime) { GetSystemTimeAsFileTime(P(0)); return 0; }
S(GetSystemTimePreciseAsFileTime) { GetSystemTimePreciseAsFileTime(P(0)); return 0; }
S(GetSystemTime) { GetSystemTime(P(0)); return 0; }
S(GetLocalTime) { GetLocalTime(P(0)); return 0; }
S(GetTimeZoneInformation) { return GetTimeZoneInformation(P(0)); }
S(GetDynamicTimeZoneInformation) { return GetDynamicTimeZoneInformation(P(0)); }
S(CompareFileTime) { return CompareFileTime(P(0),P(1)); }
S(FileTimeToSystemTime) { return FileTimeToSystemTime(P(0),P(1)); }
S(FileTimeToLocalFileTime) { return FileTimeToLocalFileTime(P(0),P(1)); }
S(SystemTimeToFileTime) { return SystemTimeToFileTime(P(0),P(1)); }
S(Sleep) { Sleep(a[0]); return 0; }
S(SleepEx) { return SleepEx(a[0],a[1]); }

S(GetCommandLineW) {
    static WCHAR *command;
    if(!command) {
        WCHAR *src=GetCommandLineW(); size_t n=0;
        while(src[n]) ++n;
        command=HeapAlloc(GetProcessHeap(),0,(n+1)*2);
        if(!command) return 0;
        for(size_t i=0;i<=n;i++) command[i]=src[i];
    }
    return ptr32(command);
}
S(WideCharToMultiByte) { return WideCharToMultiByte(a[0],a[1],P(2),a[3],P(4),a[5],P(6),P(7)); }
S(FreeResource) { return FreeResource(P(0)); }
S(CreateFileA) { return HandleToLong(CreateFileA(P(0),a[1],a[2],NULL,a[4],a[5],H(6))); }
S(CreateFileW) { return HandleToLong(CreateFileW(P(0),a[1],a[2],NULL,a[4],a[5],H(6))); }
S(CloseHandle) { return CloseHandle(H(0)); }
S(FindResourceA) { return ptr32(FindResourceA(a[0]?P(0):image,P(1),P(2))); }
S(FindResourceW) { return ptr32(FindResourceW(a[0]?P(0):image,P(1),P(2))); }
S(SizeofResource) { return SizeofResource(a[0]?P(0):image,P(1)); }
S(LoadResource) { return ptr32(LoadResource(a[0]?P(0):image,P(1))); }
S(LockResource) { return ptr32(LockResource(P(0))); }
/* A WoW64 thread owns a single COM apartment. Keep its nesting and MTA
 * holds in the same combase instance as the native side of the thread.
 * Only value types and bitness-independent buffers cross these thunks. */
static FARPROC native_export(LPCWSTR library,LPCSTR name)
{
    HMODULE mod=GetModuleHandleW(library);
    if (!mod) mod=LoadLibraryW(library);
    return mod ? GetProcAddress(mod,name) : NULL;
}
/* Both WTS_PROCESS_INFO variants store the name and SID after the
 * array, in the same guest heap allocation. Compact just the records in
 * place so Wine's WTSFreeMemory still receives the original pointer. */
static BOOL enumerate_processes32(UINT *a,BOOL extended,BOOL ansi)
{
    struct process32 { DWORD session,pid,name,sid; };
    WTS_PROCESS_INFOW *rows=NULL;
    DWORD *out=P(3),*count=P(4),total=0;
    const char *name=extended ?
        (ansi ? "WTSEnumerateProcessesExA" : "WTSEnumerateProcessesExW") :
        (ansi ? "WTSEnumerateProcessesA" : "WTSEnumerateProcessesW");
    FARPROC func=native_export(L"wtsapi32.dll",name);
    if (!func) { SetLastError(ERROR_PROC_NOT_FOUND); return FALSE; }
    if (!out || !count) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    BOOL ok;
    if (extended) {
        BOOL (WINAPI *enumerate)(HANDLE,DWORD *,DWORD,void *,DWORD *)=(void *)func;
        ok=enumerate(H(0),P(1),a[2],&rows,&total);
    } else {
        BOOL (WINAPI *enumerate)(HANDLE,DWORD,DWORD,void *,DWORD *)=(void *)func;
        ok=enumerate(H(0),a[1],a[2],&rows,&total);
    }
    if (!ok) return FALSE;
    for (DWORD i=0;i<total;i++) {
        struct process32 row={rows[i].SessionId,rows[i].ProcessId,
                              ptr32(rows[i].pProcessName),ptr32(rows[i].pUserSid)};
        __builtin_memcpy((BYTE *)rows+i*sizeof(row),&row,sizeof(row));
    }
    *out=ptr32(rows);
    *count=total;
    return TRUE;
}
S(WTSEnumerateProcessesA) { return enumerate_processes32(a,FALSE,TRUE); }
S(WTSEnumerateProcessesW) { return enumerate_processes32(a,FALSE,FALSE); }
S(WTSEnumerateProcessesExA) { return enumerate_processes32(a,TRUE,TRUE); }
S(WTSEnumerateProcessesExW) { return enumerate_processes32(a,TRUE,FALSE); }
/* The returned WTS strings, scalar values and WTSINFO contain no pointers.
 * Narrow only the output pointer, preserving the caller's adjacent DWORD. */
static BOOL query_session32(UINT *a,const char *name)
{
    BOOL (WINAPI *query)(HANDLE,DWORD,WTS_INFO_CLASS,void **,DWORD *)=
        (void *)native_export(L"wtsapi32.dll",name);
    DWORD *out=P(3);
    void *data=NULL;
    if (!query) { SetLastError(ERROR_PROC_NOT_FOUND); return FALSE; }
    BOOL ok=query(H(0),a[1],a[2],out ? &data : NULL,P(4));
    if (out && a[4]) *out=ptr32(data);
    return ok;
}
S(WTSQuerySessionInformationA) { return query_session32(a,"WTSQuerySessionInformationA"); }
S(WTSQuerySessionInformationW) { return query_session32(a,"WTSQuerySessionInformationW"); }
static BOOL register_session32(HANDLE server,HWND hwnd,DWORD flags)
{
    BOOL (WINAPI *reg)(HANDLE,HWND,DWORD)=(void *)native_export(L"wtsapi32.dll","WTSRegisterSessionNotificationEx");
    if (!reg) { SetLastError(ERROR_PROC_NOT_FOUND); return FALSE; }
    return reg(server,hwnd,flags);
}
static BOOL unregister_session32(HANDLE server,HWND hwnd)
{
    BOOL (WINAPI *unreg)(HANDLE,HWND)=(void *)native_export(L"wtsapi32.dll","WTSUnRegisterSessionNotificationEx");
    if (!unreg) { SetLastError(ERROR_PROC_NOT_FOUND); return FALSE; }
    return unreg(server,hwnd);
}
S(WTSRegisterSessionNotification) { return register_session32(NULL,H(0),a[1]); }
S(WTSRegisterSessionNotificationEx) { return register_session32(H(0),H(1),a[2]); }
S(WTSUnRegisterSessionNotification) { return unregister_session32(NULL,H(0)); }
S(WTSUnRegisterSessionNotificationEx) { return unregister_session32(H(0),H(1)); }
S(WTSFreeMemory) {
    void (WINAPI *release)(void *)=(void *)native_export(L"wtsapi32.dll","WTSFreeMemory");
    if (release) release(P(0));
    return 0;
}
static BOOL free_processes32(UINT *a,const char *name)
{
    BOOL (WINAPI *release)(DWORD,void *,DWORD)=(void *)native_export(L"wtsapi32.dll",name);
    if (!release) { SetLastError(ERROR_PROC_NOT_FOUND); return FALSE; }
    return release(a[0],P(1),a[2]);
}
S(WTSFreeMemoryExA) { return free_processes32(a,"WTSFreeMemoryExA"); }
S(WTSFreeMemoryExW) { return free_processes32(a,"WTSFreeMemoryExW"); }
/* The version resource block is byte-for-byte identical across PE32 and
 * PE32+. Only VerQueryValue's output pointer changes width. */
S(VerLanguageNameA) { return VerLanguageNameA(a[0],P(1),a[2]); }
S(VerLanguageNameW) { return VerLanguageNameW(a[0],P(1),a[2]); }
S(GetFileVersionInfoSizeW) {
    DWORD (WINAPI *size)(LPCWSTR,DWORD *)=(void *)native_export(L"version.dll","GetFileVersionInfoSizeW");
    return size ? size(P(0),P(1)) : 0;
}
S(GetFileVersionInfoW) {
    BOOL (WINAPI *read)(LPCWSTR,DWORD,DWORD,void *)=(void *)native_export(L"version.dll","GetFileVersionInfoW");
    return read && read(P(0),a[1],a[2],P(3));
}
S(VerQueryValueW) {
    BOOL (WINAPI *query)(const void *,LPCWSTR,void **,UINT *)=(void *)native_export(L"version.dll","VerQueryValueW");
    void *value=NULL;
    if (!a[2] || !query || !query(P(0),P(1),&value,P(3))) return FALSE;
    *(ULONG *)P(2)=ptr32(value);
    return TRUE;
}
/* Plain UTF-16 buffers are shared with the native Wine implementation.
 * Avoid loading SHLWAPI and its dependencies in processes that never call
 * these helpers. Returned string pointers refer to the caller's buffer. */
#define SHELL_FN(name) __typeof__(&name) fn=(void *)native_export(L"shlwapi.dll",#name)
#define SHELL_PTR(name,...) S(name) { SHELL_FN(name); return fn ? ptr32(fn(__VA_ARGS__)) : 0; }
#define SHELL_INT(name,...) S(name) { SHELL_FN(name); return fn ? fn(__VA_ARGS__) : 0; }
#define SHELL_HR(name,...) S(name) { SHELL_FN(name); return fn ? fn(__VA_ARGS__) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND); }
#define SHELL_VOID(name,...) S(name) { SHELL_FN(name); if (fn) fn(__VA_ARGS__); return 0; }
SHELL_VOID(ColorRGBToHLS,a[0],P(1),P(2),P(3))
SHELL_INT(ColorHLSToRGB,a[0],a[1],a[2])
SHELL_INT(ColorAdjustLuma,a[0],(int)a[1],a[2])
SHELL_PTR(PathFindExtensionA,P(0))
SHELL_PTR(StrRStrIW,P(0),P(1),P(2))
SHELL_INT(PathCompactPathW,P(0),P(1),a[2])
SHELL_INT(PathAppendW,P(0),P(1))
SHELL_INT(PathIsFileSpecW,P(0))
SHELL_PTR(PathFindNextComponentW,P(0))
SHELL_INT(PathGetDriveNumberW,P(0))
SHELL_INT(PathIsUNCServerW,P(0))
SHELL_INT(PathIsNetworkPathW,P(0))
SHELL_INT(PathFileExistsA,P(0))
SHELL_INT(PathFileExistsW,P(0))
SHELL_VOID(PathStripPathW,P(0))
SHELL_INT(PathIsPrefixW,P(0),P(1))
SHELL_INT(PathMatchSpecW,P(0),P(1))
SHELL_HR(PathMatchSpecExW,P(0),P(1),a[2])
SHELL_INT(PathMatchSpecA,P(0),P(1))
SHELL_HR(PathMatchSpecExA,P(0),P(1),a[2])
SHELL_INT(PathCommonPrefixW,P(0),P(1),P(2))
SHELL_PTR(PathGetArgsW,P(0))
SHELL_INT(PathIsRootW,P(0))
SHELL_INT(PathIsSameRootW,P(0),P(1))
SHELL_VOID(PathQuoteSpacesW,P(0))
SHELL_VOID(PathRemoveBlanksW,P(0))
SHELL_PTR(PathSkipRootW,P(0))
SHELL_INT(PathStripToRootW,P(0))
SHELL_VOID(PathUnquoteSpacesW,P(0))
SHELL_INT(UrlIsOpaqueW,P(0))
SHELL_INT(PathIsUNCServerShareW,P(0))
SHELL_PTR(PathFindExtensionW,P(0))
SHELL_PTR(PathFindFileNameW,P(0))
SHELL_INT(PathIsURLW,P(0))
SHELL_INT(PathIsUNCW,P(0))
SHELL_INT(PathIsRelativeW,P(0))
SHELL_PTR(PathAddBackslashW,P(0))
SHELL_INT(PathRemoveFileSpecW,P(0))
SHELL_PTR(PathRemoveBackslashW,P(0))
SHELL_VOID(PathRemoveExtensionW,P(0))
SHELL_INT(PathCanonicalizeW,P(0),P(1))
SHELL_PTR(PathCombineW,P(0),P(1),P(2))
SHELL_INT(UrlIsW,P(0),a[1])
SHELL_HR(UrlCanonicalizeW,P(0),P(1),P(2),a[3])
SHELL_HR(UrlCombineW,P(0),P(1),P(2),P(3),a[4])
SHELL_HR(UrlCreateFromPathW,P(0),P(1),P(2),a[3])
SHELL_HR(PathCreateFromUrlW,P(0),P(1),P(2),a[3])
SHELL_HR(UrlGetPartW,P(0),P(1),P(2),a[3],a[4])
SHELL_HR(UrlEscapeW,P(0),P(1),P(2),a[3])
SHELL_HR(UrlUnescapeW,P(0),P(1),P(2),a[3])
SHELL_PTR(StrChrW,P(0),a[1])
SHELL_PTR(StrRChrW,P(0),P(1),a[2])
SHELL_INT(StrCmpW,P(0),P(1))
SHELL_INT(StrCmpIW,P(0),P(1))
SHELL_INT(StrCmpNW,P(0),P(1),a[2])
SHELL_PTR(StrStrW,P(0),P(1))
SHELL_INT(StrToIntW,P(0))
#undef SHELL_VOID
#undef SHELL_HR
#undef SHELL_INT
#undef SHELL_PTR
#undef SHELL_FN
/* UUIDs are width independent. The RPC string slots in PE32 have
 * room for just one 32-bit pointer, including the RpcStringFree input. */
static LONG uuid_create32(UINT *a,const char *name)
{
    LONG (WINAPI *fn)(GUID *)=(void *)native_export(L"rpcrt4.dll",name);
    return fn ? fn(P(0)) : ERROR_PROC_NOT_FOUND;
}
static LONG uuid_string32(UINT *a,const char *name)
{
    LONG (WINAPI *fn)(const GUID *,void **)=(void *)native_export(L"rpcrt4.dll",name);
    if (!fn) return ERROR_PROC_NOT_FOUND;
    if (!a[1]) return ERROR_INVALID_PARAMETER;
    void *text=NULL;
    LONG status=fn(P(0),&text);
    *(ULONG *)P(1)=ptr32(text);
    return status;
}
static LONG uuid_parse32(UINT *a,const char *name)
{
    LONG (WINAPI *fn)(void *,GUID *)=(void *)native_export(L"rpcrt4.dll",name);
    return fn ? fn(P(0),P(1)) : ERROR_PROC_NOT_FOUND;
}
static LONG rpc_free32(UINT *a,const char *name)
{
    LONG (WINAPI *fn)(void **)=(void *)native_export(L"rpcrt4.dll",name);
    if (!fn) return ERROR_PROC_NOT_FOUND;
    if (!a[0]) return ERROR_INVALID_PARAMETER;
    void *text=ULongToPtr(*(ULONG *)P(0));
    LONG status=fn(&text);
    *(ULONG *)P(0)=ptr32(text);
    return status;
}
S(UuidCreate) { return uuid_create32(a,"UuidCreate"); }
S(UuidCreateNil) { return uuid_create32(a,"UuidCreateNil"); }
S(UuidToStringA) { return uuid_string32(a,"UuidToStringA"); }
S(UuidToStringW) { return uuid_string32(a,"UuidToStringW"); }
S(UuidFromStringA) { return uuid_parse32(a,"UuidFromStringA"); }
S(UuidFromStringW) { return uuid_parse32(a,"UuidFromStringW"); }
S(RpcStringFreeA) { return rpc_free32(a,"RpcStringFreeA"); }
S(RpcStringFreeW) { return rpc_free32(a,"RpcStringFreeW"); }
S(CoCreateGuid) {
    HRESULT (WINAPI *create)(GUID *)=(void *)native_export(L"combase.dll","CoCreateGuid");
    return create ? create(P(0)) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}
#include "psapi-host.h"
#include "toolhelp-host.h"
#include "activation-host.h"
#include "security-host.h"
#include "crypto-host.h"
/* REGHANDLE and the event descriptors keep their 64-bit widths in
 * PE32. The guest ETW provider registry has no active trace sessions
 * and never enters a callback from the other CPU mode. */
static ULONGLONG arg64(const UINT *a)
{
    return a[0]|((ULONGLONG)a[1]<<32);
}
S(RegisterEventSourceW) { return HandleToULong(RegisterEventSourceW(P(0),P(1))); }
S(DeregisterEventSource) { return DeregisterEventSource(advapi_handle(a[0])); }
S(ReportEventW) {
    WORD count=a[5];
    const DWORD *values=P(7);
    LPCWSTR local[8], *strings=local;
    if (count && !values) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (count>ARRAYSIZE(local)) {
        strings=HeapAlloc(GetProcessHeap(),0,count*sizeof(*strings));
        if (!strings) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    }
    for (unsigned i=0;i<count;i++) strings[i]=ULongToPtr(values[i]);
    BOOL ok=ReportEventW(advapi_handle(a[0]),a[1],a[2],a[3],P(4),count,a[6],strings,P(8));
    if (strings!=local) {
        DWORD error=GetLastError();
        HeapFree(GetProcessHeap(),0,strings);
        SetLastError(error);
    }
    return ok;
}
S(AllocateLocallyUniqueId) { return AllocateLocallyUniqueId(P(0)); }
S(EventRegister) { return EventRegister(P(0),(PENABLECALLBACK)P(1),P(2),P(3)); }
S(EventUnregister) { return EventUnregister(arg64(a)); }
S(EventEnabled) { return EventEnabled(arg64(a),P(2)); }
S(EventProviderEnabled) { return EventProviderEnabled(arg64(a),a[2],arg64(a+3)); }
S(EventWrite) { return EventWrite(arg64(a),P(2),a[3],P(4)); }
S(EventWriteTransfer) { return EventWriteTransfer(arg64(a),P(2),P(3),P(4),a[5],P(6)); }
S(EventSetInformation) { return EventSetInformation(arg64(a),a[2],P(3),a[4]); }

/* Predefined HKEYs are negative signed pseudo-handles. The returned
 * handle has native width, while the guest reserves only four bytes. */
#define KEY32(i) ((HKEY)LongToHandle(a[i]))
static REGSAM key_access32(REGSAM access)
{
    return (access&KEY_WOW64_64KEY) ? access : access|KEY_WOW64_32KEY;
}
S(RegOpenKeyExA) {
    HKEY key=NULL;
    LSTATUS status=RegOpenKeyExA(KEY32(0),P(1),a[2],key_access32(a[3]),a[4] ? &key : NULL);
    if (a[4]) *(ULONG *)P(4)=HandleToULong(key);
    return status;
}
S(RegCreateKeyExA) {
    HKEY key=NULL;
    struct attributes32 sa;
    if (a[6] && !convert_attributes(&sa,P(6))) return GetLastError();
    LSTATUS status=RegCreateKeyExA(KEY32(0),P(1),a[2],P(3),a[4],key_access32(a[5]),
        a[6] ? &sa.attributes : NULL,a[7] ? &key : NULL,P(8));
    if (a[7]) *(ULONG *)P(7)=HandleToULong(key);
    return status;
}
/* Key metadata, enumeration counts and FILETIMEs have fixed widths.
 * HKEYs and pointers still need widening at the service boundary. */
S(RegQueryInfoKeyA) {
    return RegQueryInfoKeyA(KEY32(0),P(1),P(2),P(3),P(4),P(5),P(6),P(7),P(8),P(9),P(10),P(11));
}
S(RegQueryInfoKeyW) {
    return RegQueryInfoKeyW(KEY32(0),P(1),P(2),P(3),P(4),P(5),P(6),P(7),P(8),P(9),P(10),P(11));
}
S(RegEnumKeyExA) {
    return RegEnumKeyExA(KEY32(0),a[1],P(2),P(3),P(4),P(5),P(6),P(7));
}
S(RegEnumKeyExW) {
    return RegEnumKeyExW(KEY32(0),a[1],P(2),P(3),P(4),P(5),P(6),P(7));
}
S(RegEnumValueA) {
    return RegEnumValueA(KEY32(0),a[1],P(2),P(3),P(4),P(5),P(6),P(7));
}
S(RegEnumValueW) {
    return RegEnumValueW(KEY32(0),a[1],P(2),P(3),P(4),P(5),P(6),P(7));
}
static DWORD value_flags32(DWORD flags)
{
    return (flags&RRF_WOW64_MASK) ? flags : flags|RRF_SUBKEY_WOW6432KEY;
}
S(RegGetValueA) { return RegGetValueA(KEY32(0),P(1),P(2),value_flags32(a[3]),P(4),P(5),P(6)); }
S(RegGetValueW) { return RegGetValueW(KEY32(0),P(1),P(2),value_flags32(a[3]),P(4),P(5),P(6)); }
S(RegQueryValueExA) { return RegQueryValueExA(KEY32(0),P(1),P(2),P(3),P(4),P(5)); }
S(RegSetValueExA) { return RegSetValueExA(KEY32(0),P(1),a[2],a[3],P(4),a[5]); }
S(RegOpenKeyExW) {
    HKEY key=NULL;
    LSTATUS status=RegOpenKeyExW(KEY32(0),P(1),a[2],key_access32(a[3]),a[4] ? &key : NULL);
    if (a[4]) *(ULONG *)P(4)=HandleToULong(key);
    return status;
}
/* Wine advapi32/registry.c preserves the original handle for an empty
 * subkey. Let the Ex thunks select the guest registry view otherwise. */
static LSTATUS open_key32(UINT *a,BOOL wide)
{
    if (!a[2]) return ERROR_INVALID_PARAMETER;
    if (!a[1] || (wide ? !*(WCHAR *)P(1) : !*(char *)P(1))) {
        *(ULONG *)P(2)=a[0];
        return ERROR_SUCCESS;
    }
    UINT ex[]={a[0],a[1],0,MAXIMUM_ALLOWED,a[2]};
    return wide ? svc_RegOpenKeyExW(ex) : svc_RegOpenKeyExA(ex);
}
S(RegOpenKeyA) { return open_key32(a,FALSE); }
S(RegOpenKeyW) { return open_key32(a,TRUE); }
S(RegCreateKeyExW) {
    HKEY key=NULL;
    struct attributes32 sa;
    if (a[6] && !convert_attributes(&sa,P(6))) return GetLastError();
    LSTATUS status=RegCreateKeyExW(KEY32(0),P(1),a[2],P(3),a[4],key_access32(a[5]),
        a[6] ? &sa.attributes : NULL,a[7] ? &key : NULL,P(8));
    if (a[7]) *(ULONG *)P(7)=HandleToULong(key);
    return status;
}
S(RegQueryValueExW) { return RegQueryValueExW(KEY32(0),P(1),P(2),P(3),P(4),P(5)); }
S(RegSetValueExW) { return RegSetValueExW(KEY32(0),P(1),a[2],a[3],P(4),a[5]); }
S(GetUserNameW) { return GetUserNameW(P(0),P(1)); }
/* The legacy entry points in Wine advapi32/registry.c select the Ex
 * operation and use the caller's default view. Preserve explicit 64-bit
 * requests and let the registry provider validate reserved arguments. */
static LSTATUS create_key32(UINT *args,BOOL wide)
{
    if (!args[2]) return ERROR_INVALID_PARAMETER;
    UINT ex[]={args[0],args[1],0,0,REG_OPTION_NON_VOLATILE,MAXIMUM_ALLOWED,0,args[2],0};
    return wide ? svc_RegCreateKeyExW(ex) : svc_RegCreateKeyExA(ex);
}
S(RegCreateKeyA) { return create_key32(a,FALSE); }
S(RegCreateKeyW) { return create_key32(a,TRUE); }
S(RegDeleteKeyExA) { return RegDeleteKeyExA(KEY32(0),P(1),key_access32(a[2]),a[3]); }
S(RegDeleteKeyExW) { return RegDeleteKeyExW(KEY32(0),P(1),key_access32(a[2]),a[3]); }
S(RegDeleteKeyA) { return RegDeleteKeyExA(KEY32(0),P(1),KEY_WOW64_32KEY,0); }
S(RegDeleteKeyW) { return RegDeleteKeyExW(KEY32(0),P(1),KEY_WOW64_32KEY,0); }
S(RegDeleteValueW) { return RegDeleteValueW(KEY32(0),P(1)); }
S(RegDeleteValueA) {
    if (!a[1]) return RegDeleteValueW(KEY32(0),NULL);
    int n=MultiByteToWideChar(CP_ACP,0,P(1),-1,NULL,0);
    if (!n) return GetLastError();
    WCHAR *name=HeapAlloc(GetProcessHeap(),0,(SIZE_T)n*sizeof(WCHAR));
    if (!name) return ERROR_NOT_ENOUGH_MEMORY;
    LSTATUS status=MultiByteToWideChar(CP_ACP,0,P(1),-1,name,n) ?
        RegDeleteValueW(KEY32(0),name) : GetLastError();
    HeapFree(GetProcessHeap(),0,name);
    return status;
}
S(RegNotifyChangeKeyValue)
{
    LSTATUS (WINAPI *watch)(HKEY,BOOL,DWORD,HANDLE,BOOL)=
        (void *)native_export(L"kernelbase.dll","RegNotifyChangeKeyValue");
    return watch ? watch(KEY32(0),a[1],a[2],LongToHandle(a[3]),a[4]) : ERROR_PROC_NOT_FOUND;
}
S(RegisterGPNotificationInternal)
{
    BOOL (WINAPI *subscribe)(HANDLE,BOOL)=
        (void *)native_export(L"kernelbase.dll","RegisterGPNotificationInternal");
    return subscribe && subscribe(LongToHandle(a[0]),a[1]);
}
S(UnregisterGPNotificationInternal)
{
    BOOL (WINAPI *unsubscribe)(HANDLE)=
        (void *)native_export(L"kernelbase.dll","UnregisterGPNotificationInternal");
    return unsubscribe && unsubscribe(LongToHandle(a[0]));
}
S(RegCloseKey) { return RegCloseKey(KEY32(0)); }
#undef KEY32

/* Use Wine's ANSI conversions and the same guest profile parser and
 * file/registry mapping as native callers, including the legacy win.ini. */
#define GetPrivateProfileStringA guest_profile_string_a
#define GetPrivateProfileIntA guest_profile_int_a
#define WritePrivateProfileStringA guest_profile_write_a
#include "wine-profile32.inc"
#undef WritePrivateProfileStringA
#undef GetPrivateProfileIntA
#undef GetPrivateProfileStringA
S(GetPrivateProfileStringA) { return guest_profile_string_a(P(0),P(1),P(2),P(3),a[4],P(5)); }
S(GetPrivateProfileIntA) { return guest_profile_int_a(P(0),P(1),a[2],P(3)); }
S(GetProfileStringA) { return guest_profile_string_a(P(0),P(1),P(2),P(3),a[4],"win.ini"); }
S(GetProfileStringW) { return GetPrivateProfileStringW(P(0),P(1),P(2),P(3),a[4],L"win.ini"); }
S(GetProfileIntA) { return guest_profile_int_a(P(0),P(1),a[2],"win.ini"); }
S(GetProfileIntW) { return GetPrivateProfileIntW(P(0),P(1),a[2],L"win.ini"); }
S(WritePrivateProfileStringW) { return WritePrivateProfileStringW(P(0),P(1),P(2),P(3)); }
S(WritePrivateProfileStringA) { return guest_profile_write_a(P(0),P(1),P(2),P(3)); }
S(WriteProfileStringW) { return WritePrivateProfileStringW(P(0),P(1),P(2),L"win.ini"); }
S(WriteProfileStringA) { return guest_profile_write_a(P(0),P(1),P(2),"win.ini"); }
S(GetACP) { return GetACP(); }
S(GetThreadId) { return GetThreadId(LongToHandle(a[0])); }
S(GetExitCodeThread) { return GetExitCodeThread(LongToHandle(a[0]),P(1)); }
S(SuspendThread) { return SuspendThread(LongToHandle(a[0])); }
S(ResumeThread) { return ResumeThread(LongToHandle(a[0])); }
S(GetComputerNameW) { return GetComputerNameW(P(0),P(1)); }
S(GetComputerNameExW) { return GetComputerNameExW(a[0],P(1),P(2)); }
S(GetComputerNameExA) { return GetComputerNameExA(a[0],P(1),P(2)); }
S(GetThreadPriority) { return GetThreadPriority(LongToHandle(a[0])); }
S(SetThreadPriority) { return SetThreadPriority(LongToHandle(a[0]),a[1]); }
S(GetPriorityClass) { return GetPriorityClass(LongToHandle(a[0])); }
S(SetPriorityClass) { return SetPriorityClass(LongToHandle(a[0]),a[1]); }
S(SetThreadAffinityMask) { return SetThreadAffinityMask(LongToHandle(a[0]),a[1]); }
S(GetShortPathNameW) { return GetShortPathNameW(P(0),P(1),a[2]); }
S(GetFileAttributesExW) { return GetFileAttributesExW(P(0),a[1],P(2)); }
S(GetFileSizeEx) { return GetFileSizeEx(H(0),P(1)); }
S(CreateIoCompletionPort) {
    return ptr32(CreateIoCompletionPort(LongToHandle(a[0]),H(1),a[2],a[3]));
}
S(PostQueuedCompletionStatus) {
    return PostQueuedCompletionStatus(H(0),a[1],a[2],P(3));
}
S(GetQueuedCompletionStatus) {
    ULONG_PTR key;
    OVERLAPPED *overlapped=NULL;
    if (!a[1] || !a[2] || !a[3]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    BOOL ok=GetQueuedCompletionStatus(H(0),P(1),&key,&overlapped,a[4]);
    *(ULONG *)P(3)=PtrToUlong(overlapped);
    if (ok || overlapped) *(ULONG *)P(2)=(ULONG)key;
    return ok;
}
S(GetQueuedCompletionStatusEx) {
    /* Translate in batches. lpOverlapped is an opaque 32-bit cookie. */
    OVERLAPPED_ENTRY entries[64];
    struct entry32 { ULONG key,overlapped,status,bytes; } *out=P(1);
    DWORD total=0,previous=GetLastError();
    if (!out || !a[2] || !a[3]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    do {
        DWORD count=0,batch=min(a[2]-total,ARRAYSIZE(entries));
        if (!GetQueuedCompletionStatusEx(H(0),entries,batch,&count,total ? 0 : a[4],total ? FALSE : a[5])) {
            if (total) SetLastError(previous);
            break;
        }
        for (DWORD i=0;i<count;i++)
            out[total+i]=(struct entry32){(ULONG)entries[i].lpCompletionKey,PtrToUlong(entries[i].lpOverlapped),
                                          (ULONG)entries[i].Internal,entries[i].dwNumberOfBytesTransferred};
        total+=count;
        if (count<batch) break;
    } while (total<a[2]);
    *(ULONG *)P(3)=total;
    return total!=0;
}
S(OutputDebugStringW) { OutputDebugStringW(P(0)); return 0; }
S(OutputDebugStringA) { OutputDebugStringA(P(0)); return 0; }
S(GetProcessAffinityMask) {
    DWORD_PTR process=0,system=0;
    if (!GetProcessAffinityMask(LongToHandle(a[0]),&process,&system)) return FALSE;
    *(ULONG *)P(1)=(ULONG)process;
    *(ULONG *)P(2)=(ULONG)system;
    return TRUE;
}
S(GetTempPathW) { return GetTempPathW(a[0],P(1)); }
S(GetTempFileNameW) { return GetTempFileNameW(P(0),P(1),a[2],P(3)); }
S(GetDriveTypeW) { return GetDriveTypeW(P(0)); }
S(GetVolumeInformationA) { return GetVolumeInformationA(P(0),P(1),a[2],P(3),P(4),P(5),P(6),a[7]); }
S(GetVolumeInformationW) { return GetVolumeInformationW(P(0),P(1),a[2],P(3),P(4),P(5),P(6),a[7]); }
S(GetDiskFreeSpaceExW) { return GetDiskFreeSpaceExW(P(0),P(1),P(2),P(3)); }
/* Convert the 12-byte PE32 SECURITY_ATTRIBUTES and sign-extend the paging
 * file pseudo-handle. Section data and views remain in Wine's VM manager. */
static NTSTATUS create_mapping32(UINT *a, BOOL wide)
{
    struct attributes32 sa;
    if (a[1] && !convert_attributes(&sa,P(1))) return 0;
    HANDLE (WINAPI *create)(HANDLE,SECURITY_ATTRIBUTES *,DWORD,DWORD,DWORD,const void *)=
        (void *)native_export(L"kernel32.dll",wide ? "CreateFileMappingW" : "CreateFileMappingA");
    return create ? HandleToLong(create(LongToHandle(a[0]),a[1]?&sa.attributes:NULL,a[2],a[3],a[4],P(5))) : 0;
}
S(OpenFileMappingW) { return HandleToLong(OpenFileMappingW(a[0],a[1],P(2))); }
S(OpenSemaphoreW) { return HandleToLong(OpenSemaphoreW(a[0],a[1],P(2))); }
S(OpenMutexW) {
    HANDLE (WINAPI *open)(DWORD,BOOL,LPCWSTR)=(void *)native_export(L"kernelbase.dll","OpenMutexW");
    return open ? HandleToLong(open(a[0],a[1],P(2))) : 0;
}
S(FlushViewOfFile) { return FlushViewOfFile(P(0),a[1]); }
S(VirtualLock) { return VirtualLock(P(0),a[1]); }
S(VirtualUnlock) { return VirtualUnlock(P(0),a[1]); }
S(CreateFileMappingW) {return create_mapping32(a,TRUE);}
S(CreateFileMappingA) {return create_mapping32(a,FALSE);}
static NTSTATUS map_view32(UINT *a,void *base)
{
    void *p=MapViewOfFileEx(H(0),a[1],a[2],a[3],a[4],base);
    if ((ULONG_PTR)p>user_limit || (p && a[4] && a[4]-1>user_limit-(ULONG_PTR)p)) {
        UnmapViewOfFile(p);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    return ptr32(p);
}
S(MapViewOfFile) { return map_view32(a,NULL); }
S(MapViewOfFileEx) { return map_view32(a,P(5)); }
S(SearchPathW) {
    WCHAR *part=NULL;
    DWORD len=SearchPathW(P(0),P(1),P(2),a[3],P(4),a[5] ? &part : NULL);
    if (a[5] && len && len<a[3]) *(DWORD *)P(5)=ptr32(part);
    return len;
}
S(UnmapViewOfFile) {return UnmapViewOfFile(P(0));}
S(UnmapViewOfFileEx) {return UnmapViewOfFileEx(P(0),a[1]);}
S(FindFirstFileA) {return HandleToLong(FindFirstFileA(P(0),P(1)));}
S(FindNextFileA) {return FindNextFileA(H(0),P(1));}
S(GetCurrentDirectoryA) {
    DWORD n=GetCurrentDirectoryW(0,NULL);
    WCHAR *dir=n ? HeapAlloc(GetProcessHeap(),0,n*sizeof(WCHAR)) : NULL;
    if (!dir) return 0;
    DWORD len=GetCurrentDirectoryW(n,dir), bytes=0;
    if (len && len<n) {
        bytes=WideCharToMultiByte(CP_ACP,0,dir,-1,NULL,0,NULL,NULL);
        if (bytes && bytes<=a[0]) {
            int copied=WideCharToMultiByte(CP_ACP,0,dir,-1,P(1),bytes,NULL,NULL);
            bytes=copied ? copied-1 : 0;
        }
    }
    HeapFree(GetProcessHeap(),0,dir);
    return bytes;
}
S(DeleteFileA) {return DeleteFileA(P(0));}
S(lstrcmpA) {return lstrcmpA(P(0),P(1));}
S(lstrcmpiA) {return lstrcmpiA(P(0),P(1));}
S(lstrcmpW) {return lstrcmpW(P(0),P(1));}
S(AreFileApisANSI) { return AreFileApisANSI(); }
S(GetTempPathA) { return GetTempPathA(a[0],P(1)); }
S(GetLogicalDrives) { return GetLogicalDrives(); }
S(GetVolumeNameForVolumeMountPointW) { return GetVolumeNameForVolumeMountPointW(P(0),P(1),a[2]); }
S(GetVolumePathNamesForVolumeNameW) { return GetVolumePathNamesForVolumeNameW(P(0),P(1),a[2],P(3)); }
S(GetVolumePathNameW) { return GetVolumePathNameW(P(0),P(1),a[2]); }
S(GetFinalPathNameByHandleA) { return GetFinalPathNameByHandleA(H(0),P(1),a[2],a[3]); }
S(GetFinalPathNameByHandleW) { return GetFinalPathNameByHandleW(H(0),P(1),a[2],a[3]); }
S(FindFirstVolumeW) { return HandleToLong(FindFirstVolumeW(P(0),a[1])); }
S(FindNextVolumeW) { return FindNextVolumeW(H(0),P(1),a[2]); }
S(FindFirstVolumeA) { return HandleToLong(FindFirstVolumeA(P(0),a[1])); }
S(FindNextVolumeA) { return FindNextVolumeA(H(0),P(1),a[2]); }
S(FindVolumeClose) { return FindVolumeClose(H(0)); }
S(SystemTimeToTzSpecificLocalTime) { return SystemTimeToTzSpecificLocalTime(P(0),P(1),P(2)); }
S(FindFirstFileExA) { return HandleToLong(FindFirstFileExA(P(0),a[1],P(2),a[3],P(4),a[5])); }
S(FindFirstFileExW) { return HandleToLong(FindFirstFileExW(P(0),a[1],P(2),a[3],P(4),a[5])); }
S(FindFirstFileW) { return HandleToLong(FindFirstFileW(P(0),P(1))); }
S(FindNextFileW) { return FindNextFileW(H(0),P(1)); }
S(FindFirstStreamW) { return HandleToLong(FindFirstStreamW(P(0),a[1],P(2),a[3])); }
S(FindNextStreamW) { return FindNextStreamW(H(0),P(1)); }
/* Current process, thread and effective token handles are signed. */
S(AppPolicyGetThreadInitializationType) { return AppPolicyGetThreadInitializationType(LongToHandle((LONG)a[0]),P(1)); }
S(AppPolicyGetProcessTerminationMethod) { return AppPolicyGetProcessTerminationMethod(LongToHandle((LONG)a[0]),P(1)); }
S(AppPolicyGetMediaFoundationCodecLoading) { return AppPolicyGetMediaFoundationCodecLoading(LongToHandle((LONG)a[0]),P(1)); }
S(AppPolicyGetShowDeveloperDiagnostic) { return AppPolicyGetShowDeveloperDiagnostic(LongToHandle((LONG)a[0]),P(1)); }
S(AppPolicyGetWindowingModel) { return AppPolicyGetWindowingModel(LongToHandle((LONG)a[0]),P(1)); }
S(FindClose) { return FindClose(H(0)); }
S(GetFileTime) { return GetFileTime(H(0),P(1),P(2),P(3)); }
S(SetFileTime) { return SetFileTime(H(0),P(1),P(2),P(3)); }
S(SetFileAttributesA) { return SetFileAttributesA(P(0),a[1]); }
S(SetFileAttributesW) { return SetFileAttributesW(P(0),a[1]); }
S(DeleteFileW) { return DeleteFileW(P(0)); }
S(RemoveDirectoryW) { return RemoveDirectoryW(P(0)); }
S(MoveFileW) { return MoveFileW(P(0),P(1)); }
S(MoveFileExW) { return MoveFileExW(P(0),P(1),a[2]); }
S(CopyFileW) { return CopyFileW(P(0),P(1),a[2]); }
S(CreateDirectoryW) {
    struct attributes32 sa;
    if (a[1] && !convert_attributes(&sa,P(1))) return 0;
    return CreateDirectoryW(P(0),a[1] ? &sa.attributes : NULL);
}
S(GetFullPathNameA) {
    char *part=NULL;
    DWORD result=GetFullPathNameA(P(0),a[1],P(2),a[3] ? &part : NULL);
    if (a[3] && result && result<a[1]) *(ULONG *)P(3)=ptr32(part);
    return result;
}
S(GetFullPathNameW) {
    WCHAR *part=NULL;
    DWORD result=GetFullPathNameW(P(0),a[1],P(2),a[3] ? &part : NULL);
    if (a[3] && result && result<a[1]) *(ULONG *)P(3)=ptr32(part);
    return result;
}
S(GetPrivateProfileStringW) { return GetPrivateProfileStringW(P(0),P(1),P(2),P(3),a[4],P(5)); }
S(GetPrivateProfileIntW) { return GetPrivateProfileIntW(P(0),P(1),a[2],P(3)); }
S(GetPrivateProfileSectionW) { return GetPrivateProfileSectionW(P(0),P(1),a[2],P(3)); }
S(GetPrivateProfileSectionNamesW) { return GetPrivateProfileSectionNamesW(P(0),a[1],P(2)); }
S(LocalReAlloc) { return ptr32(LocalReAlloc(P(0),a[1],a[2])); }
S(LocalSize) { return LocalSize(P(0)); }
S(LocalLock) { return ptr32(LocalLock(P(0))); }
S(LocalUnlock) { return LocalUnlock(P(0)); }
S(GlobalReAlloc) { return ptr32(GlobalReAlloc(P(0),a[1],a[2])); }
S(GetStdHandle) { return HandleToLong(GetStdHandle(a[0])); }
S(GetFileType) { return GetFileType(LongToHandle(a[0])); }
S(SetStdHandle) { return SetStdHandle(a[0],LongToHandle(a[1])); }
S(LocalAlloc) { return ptr32(LocalAlloc(a[0],a[1])); }
S(LocalFree) { return ptr32(LocalFree(P(0))); }
S(GlobalAlloc) { return ptr32(GlobalAlloc(a[0],a[1])); }
S(GlobalFree) { return ptr32(GlobalFree(P(0))); }
S(GlobalLock) { return ptr32(GlobalLock(P(0))); }
S(GlobalUnlock) { return GlobalUnlock(P(0)); }
S(GlobalSize) { return GlobalSize(P(0)); }
S(GlobalFlags) { return GlobalFlags(P(0)); }
S(GetFileSize) { return GetFileSize(H(0),P(1)); }
S(SetFilePointer) { return SetFilePointer(H(0),a[1],P(2),a[3]); }
S(SetEndOfFile) { return SetEndOfFile(H(0)); }

/* The status words and event in OVERLAPPED are pointer-sized. Marshal
 * just those fields and preserve the 64-bit byte offset on both ABIs. */
static BOOL file_lock32(UINT *a,BOOL unlock)
{
    struct overlapped32 { DWORD status,bytes,low,high,event; } *guest=P(unlock ? 4 : 5);
    OVERLAPPED io;
    if (guest) io=(OVERLAPPED){.Internal=guest->status,.InternalHigh=guest->bytes,
        .Offset=guest->low,.OffsetHigh=guest->high,.hEvent=ULongToHandle(guest->event)};
    BOOL result=unlock ? UnlockFileEx(H(0),a[1],a[2],a[3],guest ? &io : NULL) :
        LockFileEx(H(0),a[1],a[2],a[3],a[4],guest ? &io : NULL);
    if (guest) {
        guest->status=(DWORD)io.Internal;
        guest->bytes=(DWORD)io.InternalHigh;
    }
    return result;
}
S(LockFile) { return LockFile(H(0),a[1],a[2],a[3],a[4]); }
S(UnlockFile) { return UnlockFile(H(0),a[1],a[2],a[3],a[4]); }
S(LockFileEx) { return file_lock32(a,FALSE); }
S(UnlockFileEx) { return file_lock32(a,TRUE); }
S(FlushFileBuffers) { return FlushFileBuffers(H(0)); }
#include "../dlls/kernelbase-package-query.h"
S(GetCurrentPackageId) { return query_current_package(0x100,0,P(0),P(1),NULL); }
S(GetCurrentPackageInfo) { return query_current_package(0x101,a[0],P(1),P(2),P(3)); }
S(GetPackagesByPackageFamily)
{
    UINT32 *count=P(1),*names=P(2),*length=P(3);
    if (!count || !length || (*count && !names) || (*length && !P(4))) return ERROR_INVALID_PARAMETER;
    /* Size the temporary native pointer table from the immutable registration,
       not from the 32-bit caller's capacity. */
    UINT32 matches=0,chars=0;
    LONG status=GetPackagesByPackageFamily(P(0),&matches,NULL,&chars,NULL);
    if (status && status!=ERROR_INSUFFICIENT_BUFFER) return status;
    if (!matches || *count<matches || *length<chars) {
        *count=matches;
        *length=chars;
        return status;
    }
    PWSTR *full=HeapAlloc(GetProcessHeap(),0,matches*sizeof(*full));
    if (!full) return ERROR_OUTOFMEMORY;
    status=GetPackagesByPackageFamily(P(0),&matches,full,&chars,P(4));
    if (!status) {
        for (UINT32 i=0;i<matches;i++) names[i]=ptr32(full[i]);
        *count=matches;
        *length=chars;
    }
    HeapFree(GetProcessHeap(),0,full);
    return status;
}
S(GetCurrentPackageFullName) { return GetCurrentPackageFullName(P(0),P(1)); }
S(GetCurrentPackageFamilyName) { return GetCurrentPackageFamilyName(P(0),P(1)); }
S(GetCurrentPackagePath) { return GetCurrentPackagePath(P(0),P(1)); }
S(GetPackagePathByFullName) { return GetPackagePathByFullName(P(0),P(1),P(2)); }
S(GetCurrentApplicationUserModelId) { return GetCurrentApplicationUserModelId(P(0),P(1)); }

S(GetCurrentDirectoryW) { return GetCurrentDirectoryW(a[0],P(1)); }
S(SetDllDirectoryA) { return SetDllDirectoryA(P(0)); }
S(SetDllDirectoryW) { return SetDllDirectoryW(P(0)); }
S(GetDllDirectoryA) { return GetDllDirectoryA(a[0],P(1)); }
S(GetDllDirectoryW) { return GetDllDirectoryW(a[0],P(1)); }
S(AddDllDirectory) { return ptr32(AddDllDirectory(P(0))); }
S(RemoveDllDirectory) { return RemoveDllDirectory(P(0)); }
S(SetDefaultDllDirectories) { return SetDefaultDllDirectories(a[0]); }
S(SetCurrentDirectoryW) { return SetCurrentDirectoryW(P(0)); }
S(SetCurrentDirectoryA) {
    int n=MultiByteToWideChar(CP_ACP,0,P(0),-1,NULL,0);
    if (!n) return FALSE;
    WCHAR *dir=HeapAlloc(GetProcessHeap(),0,(SIZE_T)n*sizeof(*dir));
    if (!dir) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    BOOL ok=MultiByteToWideChar(CP_ACP,0,P(0),-1,dir,n) && SetCurrentDirectoryW(dir);
    DWORD saved=GetLastError();
    HeapFree(GetProcessHeap(),0,dir);
    SetLastError(saved);
    return ok;
}
S(GetFileAttributesA) { return GetFileAttributesA(P(0)); }
S(GetFileAttributesW) { return GetFileAttributesW(P(0)); }
S(GetWindowsDirectoryA) { return GetWindowsDirectoryA(P(0),a[1]); }
S(GetSystemDirectoryA) { return GetSystemDirectoryA(P(0),a[1]); }
S(lstrcpynW) { return ptr32(lstrcpynW(P(0),P(1),a[2])); }
S(lstrcpynA) { return ptr32(lstrcpynA(P(0),P(1),a[2])); }
S(GetEnvironmentStringsW) { return ptr32(GetEnvironmentStringsW()); }
S(FreeEnvironmentStringsW) { return FreeEnvironmentStringsW(P(0)); }
S(SetEnvironmentVariableA) { return SetEnvironmentVariableA(P(0),P(1)); }
S(SetEnvironmentVariableW) { return SetEnvironmentVariableW(P(0),P(1)); }
S(GetEnvironmentVariableA) { return GetEnvironmentVariableA(P(0),P(1),a[2]); }
S(GetEnvironmentVariableW) { return GetEnvironmentVariableW(P(0),P(1),a[2]); }
S(ExpandEnvironmentStringsW) { return ExpandEnvironmentStringsW(P(0),P(1),a[2]); }
struct startup_info32 {
    ULONG size,reserved,desktop,title,x,y,cx,cy,xchars,ychars,fill,flags;
    WORD show,reserved_size;
    ULONG reserved2,input,output,error;
};
_Static_assert(sizeof(struct startup_info32)==68,"STARTUPINFOW32");
S(GetStartupInfoW) {
    STARTUPINFOW src={0};
    struct startup_info32 *dst=P(0);
    GetStartupInfoW(&src);
    *dst=(struct startup_info32){sizeof(*dst),ptr32(src.lpReserved),ptr32(src.lpDesktop),ptr32(src.lpTitle),
        src.dwX,src.dwY,src.dwXSize,src.dwYSize,src.dwXCountChars,src.dwYCountChars,
        src.dwFillAttribute,src.dwFlags,src.wShowWindow,src.cbReserved2,ptr32(src.lpReserved2),
        HandleToULong(src.hStdInput),HandleToULong(src.hStdOutput),HandleToULong(src.hStdError)};
    return 0;
}
S(CreateProcessW) {
    const struct startup_info32 *src=P(8);
    struct process_info32 { ULONG process,thread,pid,tid; } *out=P(9);
    STARTUPINFOEXW startup={0};
    PROCESS_INFORMATION child={0};
    struct attributes32 process,thread;
    if (!src || !out) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if ((a[2] && !convert_attributes(&process,P(2))) ||
        (a[3] && !convert_attributes(&thread,P(3)))) return FALSE;
    DWORD size=sizeof(STARTUPINFOW);
    if (a[5] & EXTENDED_STARTUPINFO_PRESENT) {
        /* PE32 attribute lists contain pointer-sized fields. Never pass them
         * through unconverted or discard a caller's launch restrictions. */
        if (src->size<sizeof(*src)+sizeof(ULONG)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
        if (*(const ULONG *)(src+1)) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
        size=sizeof(startup);
    }
    startup.StartupInfo=(STARTUPINFOW){size,ULongToPtr(src->reserved),ULongToPtr(src->desktop),
        ULongToPtr(src->title),src->x,src->y,src->cx,src->cy,src->xchars,src->ychars,src->fill,
        src->flags,src->show,src->reserved_size,ULongToPtr(src->reserved2),LongToHandle(src->input),
        LongToHandle(src->output),LongToHandle(src->error)};
    BOOL ok=CreateProcessW(P(0),P(1),a[2]?&process.attributes:NULL,a[3]?&thread.attributes:NULL,
        a[4],a[5],P(6),P(7),&startup.StartupInfo,&child);
    *out=(struct process_info32){HandleToULong(child.hProcess),HandleToULong(child.hThread),
        child.dwProcessId,child.dwThreadId};
    return ok;
}
S(GetExitCodeProcess) { return GetExitCodeProcess(LongToHandle(a[0]),P(1)); }
S(ReleaseMutex) { return ReleaseMutex(H(0)); }
S(ReleaseSemaphore) { return ReleaseSemaphore(H(0),a[1],P(2)); }
S(PulseEvent) { return PulseEvent(H(0)); }
S(SetEvent) { return SetEvent(H(0)); }
S(ResetEvent) { return ResetEvent(H(0)); }
S(WaitForSingleObject) { return WaitForSingleObject(H(0),a[1]); }
S(WaitForSingleObjectEx) { return WaitForSingleObjectEx(H(0),a[1],a[2]); }
S(IsDebuggerPresent) { return IsDebuggerPresent(); }
S(SetErrorMode) { return SetErrorMode(a[0]); }
S(AllocConsole) { return AllocConsole(); }
S(FreeConsole) { return FreeConsole(); }
S(WriteConsoleW) { return WriteConsoleW(H(0),P(1),a[2],P(3),P(4)); }
S(GetConsoleDisplayMode) { return GetConsoleDisplayMode(P(0)); }
S(GetConsoleMode) { return GetConsoleMode(H(0),P(1)); }
S(SetConsoleMode) { return SetConsoleMode(H(0),a[1]); }
S(GetConsoleTitleW) { return GetConsoleTitleW(P(0),a[1]); }
S(SetConsoleTitleW) { return SetConsoleTitleW(P(0)); }
S(CreateMutexA) {
    struct attributes32 sa;
    if (a[0] && !convert_attributes(&sa,P(0))) return 0;
    return HandleToLong(CreateMutexA(a[0] ? &sa.attributes : NULL,a[1],P(2)));
}
S(CreateMutexW) {
    struct attributes32 sa;
    if (a[0] && !convert_attributes(&sa,P(0))) return 0;
    return HandleToLong(CreateMutexW(a[0] ? &sa.attributes : NULL,a[1],P(2)));
}
S(AddAtomW) { return AddAtomW(P(0)); }
S(FindAtomW) { return FindAtomW(P(0)); }
S(FindAtomA) { return FindAtomA(P(0)); }
S(DeleteAtom) { return DeleteAtom(a[0]); }
S(GlobalAddAtomW) { return GlobalAddAtomW(P(0)); }
S(GlobalAddAtomA) { return GlobalAddAtomA(P(0)); }
S(GlobalFindAtomW) { return GlobalFindAtomW(P(0)); }
S(GlobalDeleteAtom) { return GlobalDeleteAtom(a[0]); }
S(CreateMutexExA) {
    struct attributes32 sa;
    if (a[0] && !convert_attributes(&sa,P(0))) return 0;
    return HandleToLong(CreateMutexExA(a[0] ? &sa.attributes : NULL,P(1),a[2],a[3]));
}
S(CreateMutexExW) {
    struct attributes32 sa;
    if (a[0] && !convert_attributes(&sa,P(0))) return 0;
    return HandleToLong(CreateMutexExW(a[0] ? &sa.attributes : NULL,P(1),a[2],a[3]));
}
S(CreateEventExA) {
    struct attributes32 sa;
    if (a[0] && !convert_attributes(&sa,P(0))) return 0;
    return HandleToLong(CreateEventExA(a[0] ? &sa.attributes : NULL,P(1),a[2],a[3]));
}
S(CreateEventExW) {
    struct attributes32 sa;
    if (a[0] && !convert_attributes(&sa,P(0))) return 0;
    return HandleToLong(CreateEventExW(a[0] ? &sa.attributes : NULL,P(1),a[2],a[3]));
}
S(CreateWaitableTimerExW) {
    struct attributes32 sa;
    if (a[0] && !convert_attributes(&sa,P(0))) return 0;
    return HandleToLong(CreateWaitableTimerExW(a[0] ? &sa.attributes : NULL,P(1),a[2],a[3]));
}
S(SetWaitableTimer) {
    /* The broker has no timer APC delivery. Keep guest code pointers
     * in the guest's ABI and report the native policy. */
    if (a[3]) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    return SetWaitableTimer(H(0),P(1),(LONG)a[2],NULL,P(4),a[5]);
}
S(CancelWaitableTimer) { return CancelWaitableTimer(H(0)); }
S(CreateSemaphoreExW) {
    struct attributes32 sa;
    if (a[0] && !convert_attributes(&sa,P(0))) return 0;
    return HandleToLong(CreateSemaphoreExW(a[0] ? &sa.attributes : NULL,a[1],a[2],P(3),a[4],a[5]));
}
S(CreateEventA) {
    struct attributes32 sa;
    if (a[0] && !convert_attributes(&sa,P(0))) return 0;
    return HandleToLong(CreateEventA(a[0] ? &sa.attributes : NULL,a[1],a[2],P(3)));
}
S(CreateEventW) {
    struct attributes32 sa;
    if (a[0] && !convert_attributes(&sa,P(0))) return 0;
    return HandleToLong(CreateEventW(a[0] ? &sa.attributes : NULL,a[1],a[2],P(3)));
}
S(CreateSemaphoreW) {
    struct attributes32 sa;
    if (a[0] && !convert_attributes(&sa,P(0))) return 0;
    return HandleToLong(CreateSemaphoreW(a[0] ? &sa.attributes : NULL,a[1],a[2],P(3)));
}
__declspec(dllimport) LONG WINAPI RtlCompareUnicodeStrings(LPCWCH,SIZE_T,LPCWCH,SIZE_T,BOOLEAN);
S(RtlCompareUnicodeStrings) { return RtlCompareUnicodeStrings(P(0),a[1],P(2),a[3],a[4]); }
S(RtlUpcaseUnicodeChar)
{
    WCHAR (WINAPI *upper)(WCHAR)=(void *)native_export(L"ntdll.dll","RtlUpcaseUnicodeChar");
    return upper ? upper(a[0]) : (WCHAR)a[0];
}
S(RtlDowncaseUnicodeChar)
{
    WCHAR (WINAPI *lower)(WCHAR)=(void *)native_export(L"ntdll.dll","RtlDowncaseUnicodeChar");
    return lower ? lower(a[0]) : (WCHAR)a[0];
}
/* The address bytes have identical layouts. Keep the wide terminator
 * pointer out of the 32-bit caller's stack and return a single DWORD. */
S(RtlIpv4StringToAddressW)
{
    NTSTATUS (WINAPI *parse)(LPCWSTR,BOOLEAN,LPCWSTR *,void *)=
        (void *)native_export(L"ntdll.dll","RtlIpv4StringToAddressW");
    if (!parse || !a[0] || !a[2] || !a[3]) return (NTSTATUS)0xc000000d;
    LPCWSTR end=NULL;
    NTSTATUS status=parse(P(0),a[1],&end,P(3));
    if (end) *(DWORD *)P(2)=ptr32(end);
    return status;
}
S(RtlIpv6StringToAddressW)
{
    NTSTATUS (WINAPI *parse)(LPCWSTR,LPCWSTR *,void *)=
        (void *)native_export(L"ntdll.dll","RtlIpv6StringToAddressW");
    if (!parse || !a[0] || !a[1] || !a[2]) return (NTSTATUS)0xc000000d;
    LPCWSTR end=NULL;
    NTSTATUS status=parse(P(0),&end,P(2));
    if (end) *(DWORD *)P(1)=ptr32(end);
    return status;
}
S(RtlIpv4AddressToStringW)
{
    WCHAR *(WINAPI *format)(const void *,WCHAR *)=(void *)native_export(L"ntdll.dll","RtlIpv4AddressToStringW");
    return format ? ptr32(format(P(0),P(1))) : 0;
}
S(RtlIpv6AddressToStringExW)
{
    NTSTATUS (WINAPI *format)(const void *,DWORD,USHORT,WCHAR *,DWORD *)=
        (void *)native_export(L"ntdll.dll","RtlIpv6AddressToStringExW");
    return format ? format(P(0),a[1],a[2],P(3),P(4)) : (NTSTATUS)0xc000007a;
}
/* PE32 imports can use an override while the native host must retain
 * Wine's own namespace. Query the same contract map used by the importer. */
static NTSTATUS query_contract(const UNICODE_STRING32 *source, BOOLEAN *in_schema, BOOLEAN *present)
{
    UNICODE_STRING name;
    if (!source || !source->Buffer || !present) return STATUS_INVALID_PARAMETER;
    DWORD result=Wow64Module(WOW_MODULE_QUERY_CONTRACT,source->Buffer,
                             source->Length/sizeof(WCHAR),in_schema!=NULL);
    if (result) {
        if (result==4) return STATUS_INVALID_PARAMETER;
        if (in_schema) *in_schema=result>=2;
        *present=result==3;
        return 0;
    }
    unicode_str_32to64(&name,source);
    if (in_schema) {
        NTSTATUS (WINAPI *query)(const UNICODE_STRING *,BOOLEAN *,BOOLEAN *)=
            (void *)native_export(L"ntdll.dll","ApiSetQueryApiSetPresenceEx");
        return query ? query(&name,in_schema,present) : (NTSTATUS)0xc000007a;
    }
    NTSTATUS (WINAPI *query)(const UNICODE_STRING *,BOOLEAN *)=
        (void *)native_export(L"ntdll.dll","ApiSetQueryApiSetPresence");
    return query ? query(&name,present) : (NTSTATUS)0xc000007a;
}
S(ApiSetQueryApiSetPresence) { return query_contract(P(0),NULL,P(1)); }
S(ApiSetQueryApiSetPresenceEx) { return a[1] ? query_contract(P(0),P(1),P(2)) : STATUS_INVALID_PARAMETER; }
/* The environment block has no native-width pointers. Only the returned
 * pointer itself needs narrowing, just like GetEnvironmentStringsW. */
S(RtlCreateEnvironment)
{
    NTSTATUS (WINAPI *create)(BOOLEAN,WCHAR **)=(void *)native_export(L"ntdll.dll","RtlCreateEnvironment");
    if (!create) return (NTSTATUS)0xc000007a;
    if (!a[1]) return STATUS_INVALID_PARAMETER;
    WCHAR *env=NULL;
    NTSTATUS status=create(a[0],&env);
    if (!status) *(ULONG *)P(1)=ptr32(env);
    return status;
}
S(RtlCreateEnvironmentEx)
{
    NTSTATUS (WINAPI *create)(void *,WCHAR **,ULONG)=(void *)native_export(L"ntdll.dll","RtlCreateEnvironmentEx");
    if (!create) return (NTSTATUS)0xc000007a;
    if (!a[1]) return STATUS_INVALID_PARAMETER;
    WCHAR *env=NULL;
    NTSTATUS status=create(P(0),&env,a[2]);
    if (!status) *(ULONG *)P(1)=ptr32(env);
    return status;
}
S(RtlDestroyEnvironment)
{
    NTSTATUS (WINAPI *destroy)(WCHAR *)=(void *)native_export(L"ntdll.dll","RtlDestroyEnvironment");
    return destroy ? destroy(P(0)) : (NTSTATUS)0xc000007a;
}
/* A successful setter can reallocate an explicit block. Keep the process
 * environment case (NULL pointer-to-pointer) distinct from a guest address. */
static NTSTATUS set_native_environment(UINT *a,BOOL counted)
{
    ULONG *slot=P(0);
    WCHAR *block=slot ? ULongToPtr(*slot) : NULL;
    NTSTATUS status;
    if (counted) {
        NTSTATUS (WINAPI *set)(WCHAR **,const WCHAR *,SIZE_T,const WCHAR *,SIZE_T)=
            (void *)native_export(L"ntdll.dll","RtlSetEnvironmentVar");
        if (!set) return (NTSTATUS)0xc000007a;
        status=set(slot ? &block : NULL,P(1),a[2],P(3),a[4]);
    } else {
        UNICODE_STRING name,value;
        NTSTATUS (WINAPI *set)(WCHAR **,UNICODE_STRING *,UNICODE_STRING *)=
            (void *)native_export(L"ntdll.dll","RtlSetEnvironmentVariable");
        if (!set) return (NTSTATUS)0xc000007a;
        status=set(slot ? &block : NULL,unicode_str_32to64(&name,P(1)),unicode_str_32to64(&value,P(2)));
    }
    if (!status && slot) *slot=ptr32(block);
    return status;
}
S(RtlSetEnvironmentVar) { return set_native_environment(a,TRUE); }
S(RtlSetEnvironmentVariable) { return set_native_environment(a,FALSE); }

static NTSTATUS counted_environment(UINT *a,const char *function)
{
    NTSTATUS (WINAPI *call)(const WCHAR *,const WCHAR *,SIZE_T,WCHAR *,SIZE_T,SIZE_T *)=
        (void *)native_export(L"ntdll.dll",function);
    if (!call) return (NTSTATUS)0xc000007a;
    SIZE_T length=0;
    NTSTATUS status=call(P(0),P(1),a[2],P(3),a[4],&length);
    if (a[5]) *(ULONG *)P(5)=(ULONG)length;
    return status;
}
S(RtlQueryEnvironmentVariable) { return counted_environment(a,"RtlQueryEnvironmentVariable"); }
S(RtlExpandEnvironmentStrings) { return counted_environment(a,"RtlExpandEnvironmentStrings"); }

static NTSTATUS unicode_environment(UINT *a,BOOL expand)
{
    UNICODE_STRING source,dest;
    UNICODE_STRING32 *output=P(2);
    if (!unicode_str_32to64(&source,P(1)) || !unicode_str_32to64(&dest,output))
        return STATUS_INVALID_PARAMETER;
    NTSTATUS status;
    if (expand) {
        NTSTATUS (WINAPI *call)(const WCHAR *,const UNICODE_STRING *,UNICODE_STRING *,ULONG *)=
            (void *)native_export(L"ntdll.dll","RtlExpandEnvironmentStrings_U");
        if (!call) return (NTSTATUS)0xc000007a;
        status=call(P(0),&source,&dest,P(3));
    } else {
        NTSTATUS (WINAPI *call)(WCHAR *,UNICODE_STRING *,UNICODE_STRING *)=
            (void *)native_export(L"ntdll.dll","RtlQueryEnvironmentVariable_U");
        if (!call) return (NTSTATUS)0xc000007a;
        status=call(P(0),&source,&dest);
    }
    output->Length=dest.Length;
    return status;
}
S(RtlQueryEnvironmentVariable_U) { return unicode_environment(a,FALSE); }
S(RtlExpandEnvironmentStrings_U) { return unicode_environment(a,TRUE); }
S(RtlDllShutdownInProgress)
{
    BOOLEAN (WINAPI *query)(void)=(void *)native_export(L"ntdll.dll","RtlDllShutdownInProgress");
    return query ? query() : FALSE;
}
S(RtlGetVersion)
{
    NTSTATUS (WINAPI *get)(OSVERSIONINFOW *)=(void *)native_export(L"ntdll.dll","RtlGetVersion");
    return get ? get(P(0)) : (NTSTATUS)0xc000007a;
}
S(RtlGetNtVersionNumbers)
{
    void (WINAPI *get)(DWORD *,DWORD *,DWORD *)=(void *)native_export(L"ntdll.dll","RtlGetNtVersionNumbers");
    if (get) get(P(0),P(1),P(2));
    return 0;
}
S(RtlVerifyVersionInfo)
{
    NTSTATUS (WINAPI *verify)(OSVERSIONINFOEXW *,DWORD,DWORDLONG)=
        (void *)native_export(L"ntdll.dll","RtlVerifyVersionInfo");
    return verify ? verify(P(0),a[1],arg64(a+2)) : (NTSTATUS)0xc000007a;
}
S(GetVersion) { return GetVersion(); }
S(GetVersionExA) { return GetVersionExA(P(0)); }
S(GetVersionExW) { return GetVersionExW(P(0)); }
S(VerifyVersionInfoW) { return VerifyVersionInfoW(P(0),a[1],arg64(a+2)); }
S(OpenProcess) { return HandleToLong(OpenProcess(a[0],a[1],a[2])); }
S(OpenThread) { return HandleToLong(OpenThread(a[0],a[1],a[2])); }
S(DuplicateHandle) {
    HANDLE h;
    if (!DuplicateHandle(LongToHandle((LONG)a[0]),LongToHandle((LONG)a[1]),LongToHandle((LONG)a[2]),
            a[3] ? &h : NULL,a[4],a[5],a[6])) return FALSE;
    if (a[3]) *(DWORD *)P(3)=HandleToLong(h);
    return TRUE;
}
S(ProcessIdToSessionId) { return ProcessIdToSessionId(a[0],P(1)); }
S(GetSystemWindowsDirectoryW) { return GetSystemWindowsDirectoryW(P(0),a[1]); }
S(GetUserDefaultUILanguage) { return GetUserDefaultUILanguage(); }
S(GetSystemDefaultUILanguage) { return GetSystemDefaultUILanguage(); }
S(GetThreadUILanguage) { return GetThreadUILanguage(); }
S(SetThreadUILanguage) { return SetThreadUILanguage(a[0]); }
S(GetUserPreferredUILanguages) { return GetUserPreferredUILanguages(a[0],P(1),P(2),P(3)); }
S(GetSystemPreferredUILanguages) { return GetSystemPreferredUILanguages(a[0],P(1),P(2),P(3)); }
S(GetThreadPreferredUILanguages) { return GetThreadPreferredUILanguages(a[0],P(1),P(2),P(3)); }
S(SetThreadPreferredUILanguages) { return SetThreadPreferredUILanguages(a[0],P(1),P(2)); }
S(GetProcessPreferredUILanguages) { return GetProcessPreferredUILanguages(a[0],P(1),P(2),P(3)); }
S(SetProcessPreferredUILanguages) { return SetProcessPreferredUILanguages(a[0],P(1),P(2)); }
S(CreateMemoryResourceNotification) { return HandleToLong(CreateMemoryResourceNotification(a[0])); }
S(GetLongPathNameW) { return GetLongPathNameW(P(0),P(1),a[2]); }
S(FindResourceExW) { return ptr32(FindResourceExW(a[0]?P(0):image,P(1),P(2),a[3])); }
S(GetStringScripts) { return GetStringScripts(a[0],P(1),a[2],P(3),a[4]); }
S(RtlLogUnexpectedCodepath) {
    LONG (WINAPI *log)(const DWORD *)=(void *)native_export(L"ntdll.dll","RtlLogUnexpectedCodepath");
    return log ? log(P(0)) : (NTSTATUS)0xc0000002;
}
S(GetStringTypeExW) { return GetStringTypeExW(a[0],a[1],P(2),a[3],P(4)); }
S(GetFileInformationByHandle) { return GetFileInformationByHandle(H(0),P(1)); }
/* The supported information classes contain no pointers or handles. */
S(GetFileInformationByHandleEx) { return GetFileInformationByHandleEx(H(0),a[1],P(2),a[3]); }
S(SetFileInformationByHandle) { return SetFileInformationByHandle(H(0),a[1],P(2),a[3]); }
S(IsProcessInJob) { return IsProcessInJob(LongToHandle((LONG)a[0]),H(1),P(2)); }
S(QueryInformationJobObject) { return QueryInformationJobObject(H(0),a[1],P(2),a[3],P(4)); }
S(SetThreadIdealProcessor) { return SetThreadIdealProcessor(LongToHandle((LONG)a[0]),a[1]); }
S(IsThreadAFiber) { return IsThreadAFiber(); }
S(SwitchToThread) { return SwitchToThread(); }
S(SignalObjectAndWait) { return SignalObjectAndWait(H(0),H(1),a[2],a[3]); }
S(HeapValidate) { return HeapValidate(H(0),a[1],P(2)); }
S(lstrcmpiW) { return lstrcmpiW(P(0),P(1)); }
S(GetDiskFreeSpaceW) { return GetDiskFreeSpaceW(P(0),P(1),P(2),P(3),P(4)); }
S(GetDiskFreeSpaceA) { return GetDiskFreeSpaceA(P(0),P(1),P(2),P(3),P(4)); }
S(LocalFileTimeToFileTime) { return LocalFileTimeToFileTime(P(0),P(1)); }
S(DosDateTimeToFileTime) { return DosDateTimeToFileTime(a[0],a[1],P(2)); }
S(FileTimeToDosDateTime) { return FileTimeToDosDateTime(P(0),P(1),P(2)); }
S(TzSpecificLocalTimeToSystemTime) { return TzSpecificLocalTimeToSystemTime(P(0),P(1),P(2)); }
S(SetThreadLocale) { return SetThreadLocale(a[0]); }
S(GetProcessId) { return GetProcessId(LongToHandle((LONG)a[0])); }
S(QueryFullProcessImageNameW) { return QueryFullProcessImageNameW(LongToHandle((LONG)a[0]),a[1],P(2),P(3)); }
S(QueryFullProcessImageNameA) { return QueryFullProcessImageNameA(LongToHandle((LONG)a[0]),a[1],P(2),P(3)); }
S(QueryDosDeviceW) { return QueryDosDeviceW(P(0),P(1),a[2]); }
S(IsWow64Process) { return IsWow64Process(LongToHandle((LONG)a[0]),P(1)); }
S(IsWow64Process2) { return IsWow64Process2(LongToHandle((LONG)a[0]),P(1),P(2)); }
/* The cookie belongs to the caller's 32-bit address space. The browser
 * broker holds the actual state separately for each thread. */
static BOOL set_wow64_redirection(BOOL disabled, UINT *cookie)
{
    unsigned old=GuiRequest(NULL,GUI_WOW64_FS_REDIRECTION,disabled,NULL);
    if (old>1) { SetLastError(ERROR_INVALID_FUNCTION); return FALSE; }
    if (cookie) *cookie=old;
    return TRUE;
}
S(Wow64DisableWow64FsRedirection)
{
    if (!a[0]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return set_wow64_redirection(TRUE,P(0));
}
S(Wow64RevertWow64FsRedirection) { return set_wow64_redirection(!!a[0],NULL); }
S(Wow64EnableWow64FsRedirection) { return set_wow64_redirection(!(BYTE)a[0],NULL); }
S(GetWindowsDirectoryW) { return GetWindowsDirectoryW(P(0),a[1]); }
S(GetSystemDirectoryW) { return GetSystemDirectoryW(P(0),a[1]); }
S(GetSystemWow64DirectoryW) { return GetSystemWow64DirectoryW(P(0),a[1]); }
S(GetSystemWow64DirectoryA) { return GetSystemWow64DirectoryA(P(0),a[1]); }
S(GetSystemWow64Directory2W) { return GetSystemWow64Directory2W(P(0),a[1],a[2]); }
S(GetSystemWow64Directory2A) { return GetSystemWow64Directory2A(P(0),a[1],a[2]); }
S(GetDateFormatW) { return GetDateFormatW(a[0],a[1],P(2),P(3),P(4),a[5]); }
S(GetTimeFormatW) { return GetTimeFormatW(a[0],a[1],P(2),P(3),P(4),a[5]); }
S(IsDBCSLeadByteEx) { return IsDBCSLeadByteEx(a[0],a[1]); }
S(ReadProcessMemory) {
    SIZE_T count=0;
    BOOL ok=ReadProcessMemory(LongToHandle((LONG)a[0]),P(1),P(2),a[3],a[4] ? &count : NULL);
    if (a[4]) *(DWORD *)P(4)=count;
    return ok;
}
S(SetFilePointerEx) {
    LARGE_INTEGER offset={.QuadPart=arg64(a+1)};
    return SetFilePointerEx(H(0),offset,P(3),a[4]);
}
S(IsProcessorFeaturePresent) { return IsProcessorFeaturePresent(a[0]); }
S(GlobalMemoryStatusEx) { return GlobalMemoryStatusEx(P(0)); }
S(GetOEMCP) { return GetOEMCP(); }
S(GetCPInfo) { return GetCPInfo(a[0],P(1)); }
S(IsValidCodePage) { return IsValidCodePage(a[0]); }
S(IsDBCSLeadByte) { return IsDBCSLeadByte(a[0]); }
S(LCIDToLocaleName) { return LCIDToLocaleName(a[0],P(1),a[2],a[3]); }
S(LocaleNameToLCID) { return LocaleNameToLCID(P(0),a[1]); }
S(GetLocaleInfoEx) { return GetLocaleInfoEx(P(0),a[1],P(2),a[3]); }
S(GetUserDefaultLocaleName) { return GetUserDefaultLocaleName(P(0),a[1]); }
S(IsValidLocaleName) { return IsValidLocaleName(P(0)); }
S(ResolveLocaleName) { return ResolveLocaleName(P(0),P(1),a[2]); }
S(GetLocaleInfoA) { return GetLocaleInfoA(a[0],a[1],P(2),a[3]); }
S(GetLocaleInfoW) { return GetLocaleInfoW(a[0],a[1],P(2),a[3]); }
S(GetThreadLocale) { return GetThreadLocale(); }
S(GetUserDefaultLCID) { return GetUserDefaultLCID(); }
S(GetSystemDefaultLCID) { return GetSystemDefaultLCID(); }
S(GetSystemDefaultLangID) { return GetSystemDefaultLangID(); }
S(GetUserDefaultLangID) { return GetUserDefaultLangID(); }
S(IsValidLocale) { return IsValidLocale(a[0],a[1]); }
S(LCMapStringA) { return LCMapStringA(a[0],a[1],P(2),a[3],P(4),a[5]); }
S(LCMapStringW) { return LCMapStringW(a[0],a[1],P(2),a[3],P(4),a[5]); }
S(FoldStringW) { return FoldStringW(a[0],P(1),a[2],P(3),a[4]); }
/* NLSVERSIONINFO(EX) has no pointers. The last parameter is a guest
 * LPARAM, not a callback or a pointer to a 64-bit buffer. */
S(FindNLSStringEx) { return FindNLSStringEx(P(0),a[1],P(2),a[3],P(4),a[5],P(6),P(7),P(8),(LONG)a[9]); }
S(LCMapStringEx) { return LCMapStringEx(P(0),a[1],P(2),a[3],P(4),a[5],P(6),P(7),(LONG)a[8]); }
S(CompareStringEx) { return CompareStringEx(P(0),a[1],P(2),a[3],P(4),a[5],P(6),P(7),(LONG)a[8]); }
S(CompareStringA) { return CompareStringA(a[0],a[1],P(2),a[3],P(4),a[5]); }
S(CompareStringW) { return CompareStringW(a[0],a[1],P(2),a[3],P(4),a[5]); }
S(CompareStringOrdinal) { return CompareStringOrdinal(P(0),a[1],P(2),a[3],a[4]); }
S(GetStringTypeW) { return GetStringTypeW(a[0],P(1),a[2],P(3)); }
S(IsCharAlphaW) { return IsCharAlphaW((WCHAR)a[0]); }
S(IsCharAlphaNumericW) { return IsCharAlphaNumericW((WCHAR)a[0]); }
S(IsCharLowerW) { return IsCharLowerW((WCHAR)a[0]); }
S(IsCharUpperW) { return IsCharUpperW((WCHAR)a[0]); }
S(CharLowerW) { return ptr32(CharLowerW(P(0))); }
S(CharLowerBuffW) { return CharLowerBuffW(P(0),a[1]); }
S(CharUpperW) { return ptr32(CharUpperW(P(0))); }
S(CharUpperBuffW) { return CharUpperBuffW(P(0),a[1]); }
S(GetDateFormatA) { return GetDateFormatA(a[0],a[1],P(2),P(3),P(4),a[5]); }
S(GetTimeFormatA) { return GetTimeFormatA(a[0],a[1],P(2),P(3),P(4),a[5]); }
S(GetConsoleCP) { return GetConsoleCP(); }
S(GetConsoleOutputCP) { return GetConsoleOutputCP(); }
static void system_info32(UINT *a,BOOL native) {
    SYSTEM_INFO info;
    struct system_info32 {
        DWORD processor, page_size, minimum, maximum, mask, count, type, granularity;
        WORD level, revision;
    } *out=P(0);
    _Static_assert(sizeof(*out)==36,"SYSTEM_INFO32");
    if (native) GetNativeSystemInfo(&info);
    else GetSystemInfo(&info);
    *out=(struct system_info32){
        PROCESSOR_ARCHITECTURE_INTEL,info.dwPageSize,ptr32(info.lpMinimumApplicationAddress),
        (DWORD)maximum_address32(),(DWORD)info.dwActiveProcessorMask,min(info.dwNumberOfProcessors,32),
        PROCESSOR_INTEL_PENTIUM,info.dwAllocationGranularity,info.wProcessorLevel,info.wProcessorRevision
    };
    if (native) {
        out->processor=info.wProcessorArchitecture;
        out->type=info.dwProcessorType;
        out->maximum=(DWORD)min((ULONG_PTR)info.lpMaximumApplicationAddress,(ULONG_PTR)0xfffeffff);
    }
}
S(GetOsSafeBootMode)
{
    BOOL (WINAPI *get)(DWORD *)=(void *)native_export(L"kernelbase.dll","GetOsSafeBootMode");
    return get && get(P(0));
}
S(GetSystemInfo) { system_info32(a,FALSE); return 0; }
S(GetSystemDEPPolicy) { return GetSystemDEPPolicy(); }
S(SetProcessDEPPolicy) { return SetProcessDEPPolicy(a[0]); }
S(GetProcessDEPPolicy) { return GetProcessDEPPolicy(LongToHandle((LONG)a[0]),P(1),P(2)); }
S(GetProcessMitigationPolicy) { return GetProcessMitigationPolicy(LongToHandle((LONG)a[0]),a[1],P(2),a[3]); }
S(GetNativeSystemInfo) { system_info32(a,TRUE); return 0; }
S(GetNumaHighestNodeNumber) { return GetNumaHighestNodeNumber(P(0)); }
S(GetCurrentProcessorNumber) { return GetCurrentProcessorNumber(); }
S(GuestXStateFeatures) { *(DWORD64 *)P(0)=GetEnabledXStateFeatures(); return 0; }
S(GuestTicks64) { *(ULONGLONG *)P(0)=GetTickCount64(); return 0; }
S(SetThreadErrorMode) { return SetThreadErrorMode(a[0],P(1)); }
S(GetThreadErrorMode) { return GetThreadErrorMode(); }
S(GetThreadTimes) { return GetThreadTimes(LongToHandle(a[0]),P(1),P(2),P(3),P(4)); }
S(GetProcessTimes) { return GetProcessTimes(LongToHandle(a[0]),P(1),P(2),P(3),P(4)); }
S(QueryThreadCycleTime) { return QueryThreadCycleTime(LongToHandle((LONG)a[0]),P(1)); }
S(QueryProcessCycleTime) { return QueryProcessCycleTime(LongToHandle((LONG)a[0]),P(1)); }
S(SetThreadExecutionState) { return SetThreadExecutionState(a[0]); }
static BOOL get_working_set32(UINT *a,DWORD *flags)
{
    SIZE_T low,high;
    if (!GetProcessWorkingSetSizeEx(LongToHandle(a[0]),&low,&high,flags)) return FALSE;
    if (a[1]) *(ULONG *)P(1)=(ULONG)min(low,MAXDWORD);
    if (a[2]) *(ULONG *)P(2)=(ULONG)min(high,MAXDWORD);
    return TRUE;
}
static BOOL set_working_set32(UINT *a,DWORD flags)
{
    SIZE_T low=a[1]==MAXDWORD ? ~(SIZE_T)0 : a[1];
    SIZE_T high=a[2]==MAXDWORD ? ~(SIZE_T)0 : a[2];
    return SetProcessWorkingSetSizeEx(LongToHandle(a[0]),low,high,flags);
}
S(GetProcessWorkingSetSize) { return get_working_set32(a,NULL); }
S(GetProcessWorkingSetSizeEx) { return get_working_set32(a,P(3)); }
S(SetProcessWorkingSetSize) { return set_working_set32(a,0); }
S(SetProcessWorkingSetSizeEx) { return set_working_set32(a,a[3]); }
S(FlushProcessWriteBuffers) { FlushProcessWriteBuffers(); return 0; }
S(OpenEventW) { return HandleToLong(OpenEventW(a[0],a[1],P(2))); }
S(OpenEventA) { return HandleToLong(OpenEventA(a[0],a[1],P(2))); }
static DWORD wait_handles32(UINT *a,BOOL alertable)
{
    HANDLE handles[MAXIMUM_WAIT_OBJECTS];
    if (!a[0] || a[0]>MAXIMUM_WAIT_OBJECTS || !a[1]) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return WAIT_FAILED;
    }
    const DWORD *input=P(1);
    for (DWORD i=0;i<a[0];i++) handles[i]=LongToHandle((LONG)input[i]);
    return WaitForMultipleObjectsEx(a[0],handles,a[2],a[3],alertable);
}
S(WaitForMultipleObjects) { return wait_handles32(a,FALSE); }
S(WaitForMultipleObjectsEx) { return wait_handles32(a,a[4]); }

/* Keep pointer encoding bijective over PE32 addresses. Truncating a
 * rotated 64-bit pointer would discard part of the application value. */
static UINT pointer_key32(void)
{
    UINT_PTR key=(UINT_PTR)EncodePointer(NULL);
    return (UINT)key^(UINT)(key>>32);
}
S(EncodePointer) { UINT k=pointer_key32(); return __builtin_rotateright32(a[0]^k,k); }
S(DecodePointer) { UINT k=pointer_key32(); return __builtin_rotateleft32(a[0],k)^k; }
S(MultiByteToWideChar) { return MultiByteToWideChar(a[0],a[1],P(2),a[3],P(4),a[5]); }
/* Like Wine's semaphore-free critical sections, pass the lock word to
 * the shared guest address queue only if the 32-bit fast path contends. */
__declspec(dllimport) NTSTATUS WINAPI RtlWaitOnAddress(const void *,const void *,SIZE_T,const LARGE_INTEGER *);
__declspec(dllimport) void WINAPI RtlWakeAddressSingle(void *);
__declspec(dllimport) void *WINAPI RtlImageDirectoryEntryToData(void *,BOOLEAN,USHORT,ULONG *);
INT ReadWindowCaption(HWND,LPWSTR,INT);
BOOL WriteWindowCaption(HWND,LPCWSTR);
S(WriteWindowCaption) { return WriteWindowCaption(H(0),P(1)); }
LONG BuildGuestHwndList(HWND,ULONG,HWND *,ULONG *,unsigned);
S(ReadWindowCaption) { return ReadWindowCaption(H(0),P(1),a[2]); }
S(BuildGuestHwndList)
{
    /* Wine takes the snapshot before invoking callbacks. The server's
     * HWND array uses 64-bit slots, including its terminating handle. */
    if (a[1]>GUEST_WINDOW_SIBLING_LIMIT) return (NTSTATUS)0xc000000d;
    HWND *wide=HeapAlloc(GetProcessHeap(),0,a[1]*sizeof(*wide));
    if (!wide) return (NTSTATUS)0xc0000017;
    NTSTATUS result=BuildGuestHwndList(H(0),a[1],wide,P(3),a[4]);
    if (!result) {
        DWORD *handles=P(2);
        for (ULONG i=0;i<*(ULONG *)P(3);i++) handles[i]=HandleToULong(wide[i]);
    }
    HeapFree(GetProcessHeap(),0,wide);
    return result;
}
S(GuestImageDirectory) { return ptr32(RtlImageDirectoryEntryToData(P(0),a[1],a[2],P(3))); }
S(GuestOpenDatafile)
{
    if (!(a[1]&(LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_AS_IMAGE_RESOURCE))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    HMODULE module=LoadLibraryExW(P(0),NULL,a[1]);
    if (module && (!((UINT_PTR)module&3) || (UINT_PTR)module>UINT_MAX)) {
        FreeLibrary(module);
        SetLastError(ERROR_BAD_EXE_FORMAT);
        return 0;
    }
    return ptr32(module);
}
S(GuestFreeDatafile) { return (a[0]&3) && FreeLibrary(P(0)); }
S(GuestModule) { return Wow64Module(a[0],a[1],a[2],a[3]); }
S(GuestConsoleIgnore) { return SetConsoleCtrlHandler(NULL,a[0]); }
S(GuestRaiseStatus) { RaiseException(a[0],EXCEPTION_NONCONTINUABLE,0,NULL); return 0; }
/* Wine's shared/exclusive operations use the same four-byte srw_lock
 * state on both architectures. Initialization writes a pointer, so it
 * must run in the PE32 front end. */
S(AcquireSRWLockExclusive) { AcquireSRWLockExclusive(P(0)); return 0; }
S(ReleaseSRWLockExclusive) { ReleaseSRWLockExclusive(P(0)); return 0; }
S(TryAcquireSRWLockExclusive) { return TryAcquireSRWLockExclusive(P(0)); }
S(AcquireSRWLockShared) { AcquireSRWLockShared(P(0)); return 0; }
S(ReleaseSRWLockShared) { ReleaseSRWLockShared(P(0)); return 0; }
S(TryAcquireSRWLockShared) { return TryAcquireSRWLockShared(P(0)); }

S(GuestWaitAddress) { return RtlWaitOnAddress(P(0),P(1),a[2],P(3)); }
S(GuestGuiRequest) { return GuiRequest(H(0),a[1],a[2],P(3)); }
S(WaitOnAddress) { return WaitOnAddress(P(0),P(1),a[2],a[3]); }
S(WakeByAddressSingle) { WakeByAddressSingle(P(0)); return 0; }
S(WakeByAddressAll) { WakeByAddressAll(P(0)); return 0; }
S(GuestCriticalWait) {
    static const LONG zero;
    LONG *lock=P(0);
    while (!InterlockedCompareExchange(lock,0,1)) {
        NTSTATUS status=RtlWaitOnAddress(lock,&zero,sizeof(zero),NULL);
        if (status<0) return status;
    }
    return 0;
}
S(GuestCriticalWake) {
    LONG *lock=P(0);
    InterlockedExchange(lock,1);
    RtlWakeAddressSingle(lock);
    return 0;
}
UINT RegisterUserAtom(LPCWSTR);
SHORT ReadGuestKeyState(INT);
S(ReadGuestKeyState) { return ReadGuestKeyState(a[0]); }
ULONG_PTR GuestWindowProperty(HWND,LPCWSTR,HANDLE,UINT);
S(GuestWindowProperty) { return GuestWindowProperty(H(0),P(1),H(2),a[3]); }
ULONG_PTR GuestMonitor(ULONG_PTR,ULONG_PTR,UINT);
ULONG_PTR ReadDpi(ULONG_PTR,UINT);
S(GuestMonitor) { return GuestMonitor(a[0],a[1],a[2]); }
S(ReadDpi) { return ReadDpi((ULONG_PTR)LongToHandle(a[0]),a[1]); }
S(GuestSystemFont) { return GetObjectW(GetStockObject(SYSTEM_FONT),sizeof(LOGFONTW),P(0)); }
S(GetClipBox) { return GetClipBox(H(0),P(1)); }
S(MulDiv) { return MulDiv(a[0],a[1],a[2]); }
S(GuestMapKey) {
    UINT (WINAPI *map)(UINT,UINT)=(void *)native_export(L"user32.dll","MapVirtualKeyW");
    return map ? map(a[0],a[1]) : 0;
}
__declspec(dllimport) int __cdecl _vsnwprintf(WCHAR *,size_t,const WCHAR *,va_list);
S(GuestFormatInsert) {
    const WCHAR *format=P(2);
    const DWORD *args=P(3);
    ULONG_PTR native[5];
    for (int i=0; i<5; ++i) native[i]=args[i];
    /* Wine has already validated the single conversion and permits at most
     * two stars before its value. Widen only the actual I64 argument. */
    unsigned stars=0;
    for (const WCHAR *p=format; *p; ++p) {
        if (*p=='*') ++stars;
        if (*p=='I' && p[1]=='6' && p[2]=='4' && stars<=2)
            native[stars]|=(ULONG_PTR)args[stars+1]<<32;
    }
    return _vsnwprintf(P(0),a[1],format,(va_list)native);
}
S(GuestStatusToError) { return RtlNtStatusToDosError(a[0]); }
S(GuestMapWindowPoints) {
    int (WINAPI *map)(HWND,HWND,POINT *,UINT)=(void *)native_export(L"user32.dll","MapWindowPoints");
    if (!map) { SetLastError(ERROR_PROC_NOT_FOUND); return 0; }
    return map(H(0),H(1),P(2),a[3]);
}
S(TranslateCharsetInfo) { return TranslateCharsetInfo(P(0),P(1),a[2]); }
S(GetTextExtentPoint32W) { return GetTextExtentPoint32W(H(0),P(1),a[2],P(3)); }
S(GuestDoubleClickTime) {
    UINT (WINAPI *fn)(void)=(void *)native_export(L"user32.dll","GetDoubleClickTime");
    return fn ? fn() : 500;
}
S(GuestKeyboardType) {
    int (WINAPI *type)(int)=(void *)native_export(L"user32.dll","GetKeyboardType");
    return type ? type(a[0]) : 0;
}
ULONG_PTR WindowQuery(HWND,UINT,ULONG_PTR);
ULONG_PTR WindowStyleLong(HWND,INT,ULONG_PTR,UINT);
S(GuestWindowLong) { return WindowStyleLong(H(0),a[1],a[2],a[3]); }
int GetUserClassName(HWND,WCHAR *,int);
int GetUserFormatName(UINT,WCHAR *,int);
S(GetUserFormatName) { return GetUserFormatName(a[0],P(1),a[2]); }
__declspec(dllimport) NTSTATUS WINAPI RtlUnicodeToMultiByteN(char *,ULONG,ULONG *,const WCHAR *,ULONG);
S(WindowQuery) { return WindowQuery(H(0),a[1],a[2]); }
S(GetUserClassName) { return GetUserClassName(H(0),P(1),a[2]); }
S(GuestUnicodeToMultiByteN) { return RtlUnicodeToMultiByteN(P(0),a[1],P(2),P(3),a[4]); }
__declspec(dllimport) HBRUSH WINAPI ExecuteSystemColorBrush(UINT,COLORREF);
S(GuestColorBrush) { return HandleToULong(ExecuteSystemColorBrush(a[0],a[1])); }
S(RegisterUserAtom) { return RegisterUserAtom(P(0)); }
S(RegisterDisplayClass) { return RegisterDisplayClass(P(0),P(1)); }
unsigned RegisterDisplayClassAnsi(LPCWSTR,WNDPROC);
S(RegisterDisplayClassAnsi) { return RegisterDisplayClassAnsi(P(0),P(1)); }
S(GuiRequest) { return GuiRequest(H(0),a[1],a[2],P(3)); }
S(SurfacePresent) { SurfacePresent(H(0),P(1),a[2]); return 0; }
__declspec(dllimport) HMENU DisplayMenu(HDC);
S(DisplayMenu) {return ptr32(DisplayMenu(H(0)));}
S(DisplayDC) { return ptr32(DisplayDC(H(0),a[1],a[2],H(3))); }
S(DisplayWindowDC) { return ptr32(DisplayWindowDC(H(0))); }
__declspec(dllimport) HDC WINAPI ExecuteBeginWindowPaint(HWND,UINT *);
__declspec(dllimport) HDC WINAPI ExecuteBorrowWindowDC(HWND);
__declspec(dllimport) BOOL WINAPI ExecuteReturnWindowDC(HWND,HDC);
__declspec(dllimport) HWND WINAPI ExecuteWindowFromDC(HDC);
S(ExecuteGdiHandleCount)
{
    DWORD (WINAPI *count)(void)=(void *)native_export(L"gdi32.dll","ExecuteGdiHandleCount");
    if (!count) { SetLastError(ERROR_CALL_NOT_IMPLEMENTED); return 0; }
    return count();
}
S(ExecuteBeginWindowPaint) { return ptr32(ExecuteBeginWindowPaint(H(0),P(1))); }
S(ExecuteBorrowWindowDC) { return ptr32(ExecuteBorrowWindowDC(H(0))); }
S(ExecuteReturnWindowDC) { return ExecuteReturnWindowDC(H(0),H(1)); }
S(ExecuteWindowFromDC) { return ptr32(ExecuteWindowFromDC(H(0))); }
S(GetPixel) { return GetPixel(H(0),a[1],a[2]); }
__declspec(dllimport) BOOL WINAPI ExecuteLayeredWindowPixels(
    HDC,HDC,const SIZE *,const POINT *,const RECT *,COLORREF,const BLENDFUNCTION *,DWORD);
S(ExecuteLayeredWindowPixels) {
    return ExecuteLayeredWindowPixels(H(0),H(1),P(2),P(3),P(4),a[5],P(6),a[7]);
}
S(DisplayBits) { return ptr32(DisplayBits(H(0))); }
__declspec(dllimport) BOOL DisplayResizeDC(HDC,int,int);
S(DisplayResizeDC) { return DisplayResizeDC(H(0),a[1],a[2]); }
S(DisplayFreeDC) { return ptr32(DisplayFreeDC(H(0))); }
S(PatBlt) { return PatBlt(H(0),a[1],a[2],a[3],a[4],a[5]); }
S(SelectObject) { return ptr32(SelectObject(H(0),H(1))); }
S(CreateSolidBrush) { return ptr32(CreateSolidBrush(a[0])); }

S(CreateCompatibleBitmap) { return ptr32(CreateCompatibleBitmap(H(0),a[1],a[2])); }
#include "wine-getobject32.inc"
S(GetCurrentObject) { return ptr32(GetCurrentObject(H(0),a[1])); }
S(GetObjectType) { return GetObjectType(H(0)); }
S(GetObjectW) {
    if (GetObjectType(H(0))==OBJ_BITMAP) return bitmap_object32(H(0),a[1],P(2));
    return GetObjectW(H(0),a[1],P(2));
}
S(GetObjectA) {
    if (GetObjectType(H(0))==OBJ_BITMAP) return bitmap_object32(H(0),a[1],P(2));
    return GetObjectA(H(0),a[1],P(2));
}
S(GetWorldTransform) { return GetWorldTransform(H(0),P(1)); }
S(GdiFlush) { return GdiFlush(); }
S(SaveDC) { return SaveDC(H(0)); }
S(RestoreDC) { return RestoreDC(H(0),a[1]); }
S(StretchDIBits) {
    return StretchDIBits(H(0),a[1],a[2],a[3],a[4],a[5],a[6],a[7],a[8],P(9),P(10),a[11],a[12]);
}
__declspec(dllimport) BOOL WINAPI ExecuteDrawArgb(HDC,INT,INT,INT,INT,const BYTE *,INT,INT,INT,BOOL);
S(ExecuteDrawArgb) { return ExecuteDrawArgb(H(0),a[1],a[2],a[3],a[4],P(5),a[6],a[7],a[8],a[9]); }
#include "font-enumeration.h"
S(AddFontResourceExW) { return AddFontResourceExW(P(0),a[1],P(2)); }
S(RemoveFontResourceExW) { return RemoveFontResourceExW(P(0),a[1],P(2)); }
S(CreateFontIndirectW) { return ptr32(CreateFontIndirectW(P(0))); }
S(CreateFontIndirectA) { return ptr32(CreateFontIndirectA(P(0))); }
S(GetTextMetricsW) { return GetTextMetricsW(H(0),P(1)); }
S(GetTextMetricsA) { return GetTextMetricsA(H(0),P(1)); }
S(GetTextFaceW) { return GetTextFaceW(H(0),a[1],P(2)); }
S(GetFontLanguageInfo) { return GetFontLanguageInfo(H(0)); }
S(GetCharWidth32W) { return GetCharWidth32W(H(0),a[1],a[2],P(3)); }
S(GetCharWidthI) { return GetCharWidthI(H(0),a[1],a[2],P(3),P(4)); }
S(GetCharABCWidthsI) { return GetCharABCWidthsI(H(0),a[1],a[2],P(3),P(4)); }
S(GetGlyphIndicesW) { return GetGlyphIndicesW(H(0),P(1),a[2],P(3),a[4]); }
S(GetOutlineTextMetricsW) {
    /* The names are offsets, not pointers. The PE32 layout has four DWORD
     * offsets with no alignment gap after otmsUnderscorePosition. */
    struct outline32 {
        BYTE metrics[offsetof(OUTLINETEXTMETRICW,otmsUnderscorePosition)+sizeof(INT)];
        DWORD names[4];
    };
    UINT size=GetOutlineTextMetricsW(H(0),0,NULL);
    if (size<sizeof(OUTLINETEXTMETRICW)) return 0;
    const UINT delta=sizeof(OUTLINETEXTMETRICW)-sizeof(struct outline32);
    if (!a[2]) return size-delta;
    if (!a[1]) return 0;
    HANDLE heap=GetProcessHeap();
    OUTLINETEXTMETRICW *m=HeapAlloc(heap,0,size);
    if (!m) return 0;
    UINT got=GetOutlineTextMetricsW(H(0),size,m);
    if (got<sizeof(*m)) { HeapFree(heap,0,m); return 0; }
    const PSTR fields[]={m->otmpFamilyName,m->otmpFaceName,m->otmpStyleName,m->otmpFullName};
    struct outline32 *out=(void *)m;
    for (unsigned i=0;i<4;i++) out->names[i]=fields[i] ? PtrToUlong(fields[i])-delta : 0;
    UINT copied=min(a[1],got-delta);
    m->otmSize=copied;
    __movsb(P(2),(const BYTE *)m,min(copied,sizeof(*out)));
    if (copied>sizeof(*out)) __movsb((BYTE *)P(2)+sizeof(*out),(const BYTE *)(m+1),copied-sizeof(*out));
    HeapFree(heap,0,m);
    return copied;
}
S(GetCharABCWidthsW) { return GetCharABCWidthsW(H(0),a[1],a[2],P(3)); }
S(GetFontUnicodeRanges) { return GetFontUnicodeRanges(H(0),P(1)); }
S(GetFontData) { return GetFontData(H(0),a[1],a[2],P(3),a[4]); }
S(CreateCompatibleDC) {return ptr32(CreateCompatibleDC(H(0)));}
S(CreateEnhMetaFileA) { return ptr32(CreateEnhMetaFileA(H(0),P(1),P(2),P(3))); }
S(CreateEnhMetaFileW) { return ptr32(CreateEnhMetaFileW(H(0),P(1),P(2),P(3))); }
S(CloseEnhMetaFile) { return ptr32(CloseEnhMetaFile(H(0))); }
S(DeleteEnhMetaFile) { return DeleteEnhMetaFile(H(0)); }
S(GetEnhMetaFileBits) { return GetEnhMetaFileBits(H(0),a[1],P(2)); }
S(SetEnhMetaFileBits) { return ptr32(SetEnhMetaFileBits(a[0],P(1))); }
S(GetEnhMetaFileHeader) { return GetEnhMetaFileHeader(H(0),a[1],P(2)); }
S(GetEnhMetaFileDescriptionA) { return GetEnhMetaFileDescriptionA(H(0),a[1],P(2)); }
S(GetEnhMetaFileDescriptionW) { return GetEnhMetaFileDescriptionW(H(0),a[1],P(2)); }
S(GdiComment) { return GdiComment(H(0),a[1],P(2)); }
S(GetMetaFileBitsEx) { return GetMetaFileBitsEx(H(0),a[1],P(2)); }
S(SetMetaFileBitsEx) { return ptr32(SetMetaFileBitsEx(a[0],P(1))); }
S(GetMetaFileA) { return ptr32(GetMetaFileA(P(0))); }
S(GetMetaFileW) { return ptr32(GetMetaFileW(P(0))); }
S(CopyMetaFileA) { return ptr32(CopyMetaFileA(H(0),P(1))); }
S(CopyMetaFileW) { return ptr32(CopyMetaFileW(H(0),P(1))); }
S(DeleteMetaFile) { return DeleteMetaFile(H(0)); }
S(GetEnhMetaFileA) { return ptr32(GetEnhMetaFileA(P(0))); }
S(GetEnhMetaFileW) { return ptr32(GetEnhMetaFileW(P(0))); }
S(CopyEnhMetaFileA) { return ptr32(CopyEnhMetaFileA(H(0),P(1))); }
S(CopyEnhMetaFileW) { return ptr32(CopyEnhMetaFileW(H(0),P(1))); }
S(CreateBitmap) { return ptr32(CreateBitmap(a[0],a[1],a[2],a[3],P(4))); }
S(CreatePen) { return ptr32(CreatePen(a[0],a[1],a[2])); }
S(ExtCreatePen) {
    const DWORD *src=P(2);
    if (!src) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    LOGBRUSH brush={src[0],src[1],src[2]};
    return ptr32(ExtCreatePen(a[0],a[1],&brush,a[3],P(4)));
}
S(PolyBezier) { return PolyBezier(H(0),P(1),a[2]); }
S(SetGraphicsMode) { return SetGraphicsMode(H(0),a[1]); }
S(SetWorldTransform) { return SetWorldTransform(H(0),P(1)); }
S(CombineTransform) { return CombineTransform(P(0),P(1),P(2)); }
S(GetPolyFillMode) { return GetPolyFillMode(H(0)); }
S(SetPolyFillMode) { return SetPolyFillMode(H(0),a[1]); }
S(GetDCOrgEx) { return GetDCOrgEx(H(0),P(1)); }
S(ScaleViewportExtEx) { return ScaleViewportExtEx(H(0),a[1],a[2],a[3],a[4],P(5)); }
S(ScaleWindowExtEx) { return ScaleWindowExtEx(H(0),a[1],a[2],a[3],a[4],P(5)); }
S(OffsetViewportOrgEx) { return OffsetViewportOrgEx(H(0),a[1],a[2],P(3)); }
S(OffsetWindowOrgEx) { return OffsetWindowOrgEx(H(0),a[1],a[2],P(3)); }
S(SetDIBitsToDevice) { return SetDIBitsToDevice(H(0),a[1],a[2],a[3],a[4],a[5],a[6],a[7],a[8],P(9),P(10),a[11]); }
S(CreatePatternBrush) { return ptr32(CreatePatternBrush(H(0))); }
S(CreateHatchBrush) { return ptr32(CreateHatchBrush(a[0],a[1])); }
S(GetNearestColor) { return GetNearestColor(H(0),a[1]); }
S(GetBkColor) { return GetBkColor(H(0)); }
S(SetBkColor) { return SetBkColor(H(0),a[1]); }
S(GetTextColor) { return GetTextColor(H(0)); }
S(SetTextColor) { return SetTextColor(H(0),a[1]); }
S(GetBkMode) { return GetBkMode(H(0)); }
S(SetBkMode) { return SetBkMode(H(0),a[1]); }
S(GetTextAlign) { return GetTextAlign(H(0)); }
S(SetTextAlign) { return SetTextAlign(H(0),a[1]); }
S(GetTextExtentPoint32A) { return GetTextExtentPoint32A(H(0),P(1),a[2],P(3)); }
S(GetTextExtentExPointW) { return GetTextExtentExPointW(H(0),P(1),a[2],a[3],P(4),P(5),P(6)); }
S(TextOutA) { return TextOutA(H(0),a[1],a[2],P(3),a[4]); }
S(TextOutW) { return TextOutW(H(0),a[1],a[2],P(3),a[4]); }
S(ExtTextOutA) { return ExtTextOutA(H(0),a[1],a[2],a[3],P(4),P(5),a[6],P(7)); }
S(ExtTextOutW) { return ExtTextOutW(H(0),a[1],a[2],a[3],P(4),P(5),a[6],P(7)); }
S(SetPixel) { return SetPixel(H(0),a[1],a[2],a[3]); }
S(SetPixelV) { return SetPixelV(H(0),a[1],a[2],a[3]); }
S(GetROP2) { return GetROP2(H(0)); }
S(SetROP2) { return SetROP2(H(0),a[1]); }
S(GetGraphicsMode) { return GetGraphicsMode(H(0)); }
S(GetCurrentPositionEx) { return GetCurrentPositionEx(H(0),P(1)); }
S(MoveToEx) { return MoveToEx(H(0),a[1],a[2],P(3)); }
S(LineTo) { return LineTo(H(0),a[1],a[2]); }
S(Polyline) { return Polyline(H(0),P(1),a[2]); }
S(PolylineTo) { return PolylineTo(H(0),P(1),a[2]); }
S(PolyPolyline) { return PolyPolyline(H(0),P(1),P(2),a[3]); }
S(Polygon) { return Polygon(H(0),P(1),a[2]); }
S(PolyPolygon) { return PolyPolygon(H(0),P(1),P(2),a[3]); }
S(Rectangle) { return Rectangle(H(0),a[1],a[2],a[3],a[4]); }
S(RoundRect) { return RoundRect(H(0),a[1],a[2],a[3],a[4],a[5],a[6]); }
S(Ellipse) { return Ellipse(H(0),a[1],a[2],a[3],a[4]); }
S(AngleArc) {
    union { DWORD bits; FLOAT angle; } start={a[4]},sweep={a[5]};
    return AngleArc(H(0),a[1],a[2],a[3],start.angle,sweep.angle);
}
S(GetStretchBltMode) { return GetStretchBltMode(H(0)); }
S(SetStretchBltMode) { return SetStretchBltMode(H(0),a[1]); }
S(GdiAlphaBlend) {
    union { DWORD value; BLENDFUNCTION blend; } flags={a[10]};
    return GdiAlphaBlend(H(0),a[1],a[2],a[3],a[4],H(5),a[6],a[7],a[8],a[9],flags.blend);
}
S(DeleteDC) {return DeleteDC(H(0));}
S(DeleteObject) {return DeleteObject(H(0));}
S(GetStockObject) {return ptr32(GetStockObject(a[0]));}
S(CreatePalette) { return ptr32(CreatePalette(P(0))); }
S(CreateHalftonePalette) { return ptr32(CreateHalftonePalette(H(0))); }
S(GetPaletteEntries) { return GetPaletteEntries(H(0),a[1],a[2],P(3)); }
S(SelectPalette) { return ptr32(SelectPalette(H(0),H(1),a[2])); }
S(RealizePalette) { return RealizePalette(H(0)); }
S(GetDeviceCaps) {return GetDeviceCaps(H(0),a[1]);}
ULONG WINAPI DdQueryDisplaySettingsUniqueness(void);
S(GdiEntry13) { return DdQueryDisplaySettingsUniqueness(); }
S(DdQueryDisplaySettingsUniqueness) { return DdQueryDisplaySettingsUniqueness(); }
S(CreateDIBSection) {
    void *bits=NULL;
    HBITMAP b=CreateDIBSection(H(0),P(1),a[2],&bits,H(4),a[5]);
    if (b && a[3]) *(UINT *)P(3)=ptr32(bits);
    return ptr32(b);
}
/* RECT, POINT, XFORM, RGNDATA and BITMAPINFO are pointer-free. */
S(CreateRectRgn) { return ptr32(CreateRectRgn(a[0],a[1],a[2],a[3])); }
S(CreateRectRgnIndirect) { return ptr32(CreateRectRgnIndirect(P(0))); }
S(CreateRoundRectRgn) { return ptr32(CreateRoundRectRgn(a[0],a[1],a[2],a[3],a[4],a[5])); }
S(CreateEllipticRgn) { return ptr32(CreateEllipticRgn(a[0],a[1],a[2],a[3])); }
S(CreateEllipticRgnIndirect) { return ptr32(CreateEllipticRgnIndirect(P(0))); }
S(CreatePolygonRgn) { return ptr32(CreatePolygonRgn(P(0),a[1],a[2])); }
S(CreatePolyPolygonRgn) { return ptr32(CreatePolyPolygonRgn(P(0),P(1),a[2],a[3])); }
S(SetRectRgn) { return SetRectRgn(H(0),a[1],a[2],a[3],a[4]); }
S(OffsetRgn) { return OffsetRgn(H(0),a[1],a[2]); }
S(GetRgnBox) { return GetRgnBox(H(0),P(1)); }
S(CombineRgn) { return CombineRgn(H(0),H(1),H(2),a[3]); }
S(EqualRgn) { return EqualRgn(H(0),H(1)); }
S(PtInRegion) { return PtInRegion(H(0),a[1],a[2]); }
S(RectInRegion) { return RectInRegion(H(0),P(1)); }
S(GetRegionData) { return GetRegionData(H(0),a[1],P(2)); }
S(ExtCreateRegion) { return ptr32(ExtCreateRegion(P(0),a[1],P(2))); }
S(ExtSelectClipRgn) { return ExtSelectClipRgn(H(0),H(1),a[2]); }
S(SelectClipRgn) { return SelectClipRgn(H(0),H(1)); }
S(GetClipRgn) { return GetClipRgn(H(0),H(1)); }
S(IntersectClipRect) { return IntersectClipRect(H(0),a[1],a[2],a[3],a[4]); }
S(ExcludeClipRect) { return ExcludeClipRect(H(0),a[1],a[2],a[3],a[4]); }
S(OffsetClipRgn) { return OffsetClipRgn(H(0),a[1],a[2]); }
S(PtVisible) { return PtVisible(H(0),a[1],a[2]); }
S(RectVisible) { return RectVisible(H(0),P(1)); }
S(FillRgn) { return FillRgn(H(0),H(1),H(2)); }
S(PaintRgn) { return PaintRgn(H(0),H(1)); }
S(FrameRgn) { return FrameRgn(H(0),H(1),H(2),a[3],a[4]); }
S(InvertRgn) { return InvertRgn(H(0),H(1)); }
S(GetDIBits) { return GetDIBits(H(0),H(1),a[2],a[3],P(4),P(5),a[6]); }
S(BitBlt) { return BitBlt(H(0),a[1],a[2],a[3],a[4],H(5),a[6],a[7],a[8]); }
S(GetWindowOrgEx) { return GetWindowOrgEx(H(0),P(1)); }
S(SetWindowOrgEx) { return SetWindowOrgEx(H(0),a[1],a[2],P(3)); }
S(GetViewportOrgEx) { return GetViewportOrgEx(H(0),P(1)); }
S(SetViewportOrgEx) { return SetViewportOrgEx(H(0),a[1],a[2],P(3)); }
S(GetBrushOrgEx) { return GetBrushOrgEx(H(0),P(1)); }
S(SetBrushOrgEx) { return SetBrushOrgEx(H(0),a[1],a[2],P(3)); }
S(GetWindowExtEx) { return GetWindowExtEx(H(0),P(1)); }
S(SetWindowExtEx) { return SetWindowExtEx(H(0),a[1],a[2],P(3)); }
S(GetViewportExtEx) { return GetViewportExtEx(H(0),P(1)); }
S(SetViewportExtEx) { return SetViewportExtEx(H(0),a[1],a[2],P(3)); }
S(GetLayout) { return GetLayout(H(0)); }
S(LPtoDP) { return LPtoDP(H(0),P(1),a[2]); }
S(DPtoLP) { return DPtoLP(H(0),P(1),a[2]); }
S(GetMapMode) { return GetMapMode(H(0)); }
S(SetMapMode) { return SetMapMode(H(0),a[1]); }
S(SetLayout) { return SetLayout(H(0),a[1]); }
S(GetRandomRgn) { return GetRandomRgn(H(0),H(1),a[2]); }
S(CreateICW) { return ptr32(CreateICW(P(0),P(1),P(2),P(3))); }
S(CreateDCW) { return ptr32(CreateDCW(P(0),P(1),P(2),P(3))); }
S(GetDIBColorTable) {return GetDIBColorTable(H(0),a[1],a[2],P(3));}
S(SetDIBColorTable) {return SetDIBColorTable(H(0),a[1],a[2],P(3));}
S(StretchBlt) {return StretchBlt(H(0),a[1],a[2],a[3],a[4],H(5),a[6],a[7],a[8],a[9],a[10]);}
#include "thread-host.h"

#include "locale-enumeration.h"
static const service win32[] = {[CREATE_WINDOW_SERVICE & 0xfff] = wow64_NtUserCreateWindowEx};
static const service platform[] = {
#include "private-services.inc"
};
static const SYSTEM_SERVICE_TABLE syscall_tables[4] = {
    [1]={win32,ARRAYSIZE(win32)}
};
static NTSTATUS WINAPI unix_dispatch(UINT64 handle,UINT code,UINT *args)
{
    if (handle!=1 || code>=ARRAYSIZE(platform)) return STATUS_INVALID_SYSTEM_SERVICE;
    return platform[code](args);
}
NTSTATUS (WINAPI *__wine_unix_call_dispatcher)(UINT64,UINT,UINT *)=unix_dispatch;
