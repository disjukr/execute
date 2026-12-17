#define _KERNEL32_
#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <stddef.h>

/* Process-local KERNEL32 front end. PEB32 and TEB32 are installed by wow64host. */
static HMODULE main_image(void) { return *(HMODULE *)(__readfsdword(0x30)+8); }
DWORD WINAPI GuestLocaleList(DWORD,WCHAR (*)[9],DWORD);
static BOOL enum_locales(LOCALE_ENUMPROCW wide,LOCALE_ENUMPROCA ansi,DWORD flags)
{
    if (!wide && !ansi) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    DWORD count=GuestLocaleList(flags,NULL,0);
    if (count==MAXDWORD) return FALSE;
    if (!count) return TRUE;
    WCHAR (*names)[9]=HeapAlloc(GetProcessHeap(),0,count*sizeof(*names));
    if (!names) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    DWORD n=GuestLocaleList(flags,names,count);
    for (DWORD i=0;i<n && n<=count;i++) {
        if (wide) {
            if (!wide(names[i])) break;
        } else {
            char text[9];
            for (int j=0;j<9;j++) text[j]=(char)names[i][j];
            if (!ansi(text)) break;
        }
    }
    HeapFree(GetProcessHeap(),0,names);
    return n<=count;
}
BOOL WINAPI PortEnumSystemLocalesW(LOCALE_ENUMPROCW callback,DWORD flags)
{
    return enum_locales(callback,NULL,flags);
}
BOOL WINAPI PortEnumSystemLocalesA(LOCALE_ENUMPROCA callback,DWORD flags)
{
    return enum_locales(NULL,callback,flags);
}

static char *command;
char * WINAPI PortGetCommandLineA(void)
{
    if (!command) {
        WCHAR *w=GetCommandLineW();
        int len=WideCharToMultiByte(CP_ACP,0,w,-1,NULL,0,NULL,NULL);
        command=HeapAlloc(GetProcessHeap(),0,len);
        if (command) WideCharToMultiByte(CP_ACP,0,w,-1,command,len,NULL,NULL);
    }
    return command;
}
#include "module.h"
#include "thread.h"
void WINAPI PortGetStartupInfoA(STARTUPINFOA *s) { *s=(STARTUPINFOA){.cb=sizeof(*s)}; }
UINT WINAPI PortSetHandleCount(UINT n) { return n; }
/* Use Wine's locked snapshot of the current guest environment for both
 * widths. The PE32 frontend converts the snapshot instead of reading PEB64. */
#include "wine-environment32.inc"
LPSTR WINAPI PortGetEnvironmentStrings(void) { return PortGetEnvironmentStringsA(); }
BOOL WINAPI PortFreeEnvironmentStringsA(char *p) { return HeapFree(GetProcessHeap(),0,p); }
static UINT locale_codepage(LCID locale)
{
    DWORD page;
    if (GetLocaleInfoW(locale,LOCALE_IDEFAULTANSICODEPAGE|LOCALE_RETURN_NUMBER,
                       (WCHAR *)&page,sizeof(page)/sizeof(WCHAR)) && page) return page;
    return GetACP();
}
#include "wine-type32.inc"

/* The browser console accepts UTF-16 via the same guest output handle.
 * Report the original number of bytes for a multibyte code page. */
BOOL WINAPI PortWriteConsoleA(HANDLE handle,const void *buffer,DWORD size,DWORD *written,void *reserved)
{
    if (written) *written=0;
    if (size>INT_MAX || (size && !buffer)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!size) return WriteConsoleW(handle,L"",0,written,reserved);
    UINT cp=GetConsoleOutputCP();
    int len=MultiByteToWideChar(cp,0,buffer,size,NULL,0);
    if (!len) return FALSE;
    WCHAR *text=HeapAlloc(GetProcessHeap(),0,len*sizeof(WCHAR));
    if (!text) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    DWORD count;
    BOOL ok=MultiByteToWideChar(cp,0,buffer,size,text,len)==len &&
            WriteConsoleW(handle,text,len,&count,reserved);
    DWORD error=GetLastError();
    HeapFree(GetProcessHeap(),0,text);
    if (ok && written) *written=size;
    if (!ok) SetLastError(error);
    return ok;
}

#include "exception.h"
HANDLE WINAPI PortGlobalHandle(void *p) { return p; }

static IMAGE_NT_HEADERS *main_nt_headers(void)
{
    IMAGE_DOS_HEADER *dos=(IMAGE_DOS_HEADER *)main_image();
    return (IMAGE_NT_HEADERS *)((BYTE *)dos+dos->e_lfanew);
}
#include "wine-memory32.inc"
#include "wine-version32.inc"

/* PE32 SLIST_HEADER packs the pointer, depth and sequence into one
 * CMPXCHG8B operand. Use Wine's 32-bit layout and CAS loops here. */
_Static_assert(sizeof(SLIST_HEADER)==8,"SLIST_HEADER32");
#define __TRY if (1)
#define __EXCEPT_PAGE_FAULT else
#define __ENDTRY
#include "wine-slist32.inc"
#undef __ENDTRY
#undef __EXCEPT_PAGE_FAULT
#undef __TRY

#include "critical-section.h"
#define RtlAllocateHeap HeapAlloc
#define RtlFreeHeap HeapFree
#define RtlEncodePointer EncodePointer
#define RtlDecodePointer DecodePointer
#include "wine-vectored32.inc"

#define EXCEPTION_WINE_STUB 0x80000100
#define get_rva(base,offset) ((void *)((BYTE *)(base)+(offset)))
#include "wine-delay32.inc"
#undef get_rva
#undef RtlEncodePointer
#undef RtlDecodePointer
#undef RtlAllocateHeap
#undef RtlFreeHeap

static LONG dispatch_vectored(EXCEPTION_RECORD *rec, CONTEXT *ctx, BOOL continuing)
{
    LIST_ENTRY *list=continuing ? &vectored_continue_handlers : &vectored_exception_handlers;
    return call_vectored_handlers(list,rec,ctx);
}

/* Never register PE32 functions as native AMD64 callbacks. A null
 * handler changes the process-wide flag in Wine's process parameters. */
BOOL WINAPI GuestConsoleIgnore(BOOL);
static CRITICAL_SECTION console_section={.LockCount=-1};
#define FIXME(...) ((void)0)
#include "wine-console32.inc"
#include "wine-stack32.inc"
#include "wine-wer32.inc"
#include "format-message.h"

/* Keep the callback, pointer-sized CAS and context entirely in the caller's
 * ABI. Address waits use the shared desktop queue, as they do on AMD64. */
#define RtlWaitOnAddress(addr,cmp,size,timeout) WaitOnAddress(addr,cmp,size,INFINITE)
#define RtlWakeAddressAll WakeByAddressAll
#define RtlNtStatusToDosError GuestStatusToError
#define ReadPointerAcquire(addr) __atomic_load_n(addr,__ATOMIC_ACQUIRE)
#include "wine-once32.inc"
#undef ReadPointerAcquire
#undef RtlNtStatusToDosError
#undef RtlWakeAddressAll
#undef RtlWaitOnAddress
#include "fls.h"

BOOL WINAPI PortInitializeCriticalSectionEx(CRITICAL_SECTION *cs,DWORD spins,DWORD flags)
{
    /* As in Wine, the no-debug-info path uses the sentinel. */
    return PortInitializeCriticalSectionAndSpinCount(cs,spins);
}

/* The service gate returns one DWORD. Return all 64 bits in EDX:EAX. */
void WINAPI GuestTicks64(ULONGLONG *);
ULONGLONG WINAPI PortGetTickCount64(void)
{
    ULONGLONG ticks;
    GuestTicks64(&ticks);
    return ticks;
}
