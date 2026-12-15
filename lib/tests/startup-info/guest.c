/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "winternl.h"
#include "winbase.h"
#include "winuser.h"

static const HANDLE std_marker=(HANDLE)(ULONG_PTR)0x1020304050607080ULL;
static WCHAR desktop[]=L"Guest\\AuthoredDesktop", title[]=L"Authored title";
static BYTE runtime[]={0x21,0x00,0xcb,0x5a,0x73,0x77,0,0};

static BOOL startup_matches(const RTL_USER_PROCESS_PARAMETERS *p)
{
    STARTUPINFOW info;
    info.cb=0;
    info.lpReserved=(WCHAR *)std_marker;
    info.hStdInput=info.hStdOutput=info.hStdError=std_marker;
    GetStartupInfoW(&info);
    return info.cb==sizeof(info) && !info.lpReserved &&
        info.lpDesktop==p->Desktop.Buffer && info.lpTitle==p->WindowTitle.Buffer &&
        info.dwX==p->dwX && info.dwY==p->dwY && info.dwXSize==p->dwXSize &&
        info.dwYSize==p->dwYSize && info.dwXCountChars==p->dwXCountChars &&
        info.dwYCountChars==p->dwYCountChars && info.dwFillAttribute==p->dwFillAttribute &&
        info.dwFlags==p->dwFlags && info.wShowWindow==p->wShowWindow &&
        info.cbReserved2==p->RuntimeInfo.MaximumLength &&
        info.lpReserved2==(p->RuntimeInfo.MaximumLength ? (BYTE *)p->RuntimeInfo.Buffer : NULL) &&
        info.hStdInput==(p->dwFlags&STARTF_USESTDHANDLES ? p->hStdInput : std_marker) &&
        info.hStdOutput==(p->dwFlags&STARTF_USESTDHANDLES ? p->hStdOutput : std_marker) &&
        info.hStdError==(p->dwFlags&STARTF_USESTDHANDLES ? p->hStdError : std_marker);
}

static BOOL process_name_is_child(const RTL_USER_PROCESS_PARAMETERS *p)
{
    static const WCHAR name[]=L"\\child.exe";
    if (p->ImagePathName.Length<sizeof(name)-sizeof(WCHAR)) return FALSE;
    const WCHAR *suffix=p->ImagePathName.Buffer+p->ImagePathName.Length/sizeof(WCHAR)-
                        (sizeof(name)/sizeof(WCHAR)-1);
    for (unsigned i=0;i<sizeof(name)/sizeof(WCHAR)-1;++i)
        if (suffix[i]!=name[i]) return FALSE;
    return TRUE;
}

unsigned start(void)
{
    PEB *peb=RtlGetCurrentPeb();
    RTL_USER_PROCESS_PARAMETERS *p=peb->ProcessParameters;
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    WCHAR mode=GetCommandLineW()[0];
    if (!kernel || !p || !peb->FastPebLock ||
        GetProcAddress(kernel,"GetStartupInfoW")!=GetProcAddress(kernel,(const char *)71) ||
        GetProcAddress(kernel,"GetStartupInfoW")!=(FARPROC)GetStartupInfoW) return 151;
    if ((p->dwFlags&STARTF_USESTDHANDLES) || !startup_matches(p)) return 152;
    if (mode==L'C') return process_name_is_child(p) ? 43 : 158;
    if (mode==L'X') {
        /* Purely authored non-default fields in this disposable process.
         * No claim that the browser launcher propagates these on process creation. */
        RTL_USER_PROCESS_PARAMETERS original=*p;
        RtlEnterCriticalSection(peb->FastPebLock);
        p->Desktop=(UNICODE_STRING){sizeof(desktop)-2,sizeof(desktop),desktop};
        p->WindowTitle=(UNICODE_STRING){sizeof(title)-2,sizeof(title),title};
        p->RuntimeInfo=(UNICODE_STRING){4,sizeof(runtime),(WCHAR *)runtime};
        p->dwX=11; p->dwY=22; p->dwXSize=333; p->dwYSize=444;
        p->dwXCountChars=55; p->dwYCountChars=66; p->dwFillAttribute=0x75;
        p->dwFlags=STARTF_USESHOWWINDOW|STARTF_USESTDHANDLES;
        p->wShowWindow=SW_SHOWMINNOACTIVE;
        p->hStdInput=(HANDLE)0x1234; p->hStdOutput=NULL; p->hStdError=(HANDLE)(LONG_PTR)-1;
        RtlLeaveCriticalSection(peb->FastPebLock);
        BOOL ok=startup_matches(p);
        STARTUPINFOA ansi,again;
        GetStartupInfoA(&ansi);
        ok=ok && ansi.cb==sizeof(ansi) && !ansi.lpReserved && ansi.lpDesktop && ansi.lpTitle &&
            ansi.lpDesktop[5]=='\\' && ansi.lpTitle[9]=='t' &&
            ansi.dwX==11 && ansi.dwY==22 && ansi.dwXSize==333 && ansi.dwYSize==444 &&
            ansi.dwFlags==p->dwFlags && ansi.wShowWindow==p->wShowWindow &&
            ansi.cbReserved2==sizeof(runtime) && ansi.lpReserved2==runtime &&
            ansi.hStdInput==p->hStdInput && !ansi.hStdOutput && ansi.hStdError==p->hStdError;
        RtlEnterCriticalSection(peb->FastPebLock);
        *p=original;
        RtlLeaveCriticalSection(peb->FastPebLock);
        GetStartupInfoA(&again);
        if (!ok || !startup_matches(p) || again.lpTitle!=ansi.lpTitle || again.dwX!=11) return 153;
    }
    if (mode==L'L') {
        STARTUPINFOW startup={.cb=sizeof(startup)};
        PROCESS_INFORMATION child;
        WCHAR cmd[]=L"C";
        if (!CreateProcessW(L"C:\\Fixture\\child.exe",cmd,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child)) return 154;
        DWORD result=0;
        if (WaitForSingleObject(child.hProcess,5000)!=WAIT_OBJECT_0 ||
            !GetExitCodeProcess(child.hProcess,&result) || result!=43) return 155;
        if (!CloseHandle(child.hThread) || !CloseHandle(child.hProcess)) return 156;
    }
    return 42;
}

/* Stores are local to this authored PE (no synthetic host callback). */
void *memset(void *p,int value,SIZE_T size)
{
    for (SIZE_T i=0;i<size;++i) ((BYTE *)p)[i]=(BYTE)value;
    return p;
}
void *memcpy(void *dst,const void *src,SIZE_T size)
{
    for (SIZE_T i=0;i<size;++i) ((BYTE *)dst)[i]=((const BYTE *)src)[i];
    return dst;
}
