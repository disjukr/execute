/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Test-only imported dependency. Real loader PROCESS_ATTACH consumes the
 * browser-scoped virtual bytes before the app's first instruction. */
#include <windows.h>
#include "wine-gdi-lease.h"

static struct fixture_lease proof;
static BYTE storage[LEASE_MAX+1];
static HANDLE resource;

static DWORD sid_arg(void)
{
    const WCHAR *arg=GetCommandLineW();
    while (*arg && *arg!='|') ++arg;
    if (!*arg) return 0;
    DWORD result=0;
    for (++arg;*arg>='0' && *arg<='9';++arg) {
        const DWORD digit=*arg-'0';
        if (result>(0xffffffffu-digit)/10u) return 0;
        result=result*10u+digit;
    }
    return !*arg ? result : 0;
}

static DWORD u32(const BYTE *b)
{
    return (DWORD)b[0] | ((DWORD)b[1]<<8) | ((DWORD)b[2]<<16) | ((DWORD)b[3]<<24);
}

__declspec(dllexport) BOOL WINAPI ReadFontFixtureLease(struct fixture_lease *output)
{
    if (!output || !resource) return FALSE;
    *output=proof;
    return TRUE;
}

__declspec(dllexport) BOOL WINAPI DropFontFixtureLease(void)
{
    if (!resource || !RemoveFontMemResourceEx(resource)) return FALSE;
    resource=NULL;
    return TRUE;
}

BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,void *unused)
{
    (void)instance; (void)unused;
    if (reason==DLL_PROCESS_DETACH) {
        if (resource) DropFontFixtureLease();
        return TRUE;
    }
    if (reason!=DLL_PROCESS_ATTACH) return TRUE;

    const DWORD sid=sid_arg(),pid=GetCurrentProcessId(),tid=GetCurrentThreadId();
    const HANDLE file=CreateFileW(LEASE_PATH,GENERIC_READ,FILE_SHARE_READ,NULL,
                                  OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) return TRUE;
    DWORD read=0,fonts=0;
    const BOOL loaded=ReadFile(file,storage,sizeof(storage),&read,NULL);
    const BOOL closed=CloseHandle(file);
    if (!loaded || !closed || !sid || read<=20 || read>LEASE_MAX ||
        u32(storage)!=LEASE_MAGIC || u32(storage+4)!=sid || u32(storage+8)!=pid ||
        u32(storage+12)!=read-20 || u32(storage+16)!=fixture_digest(storage+20,read-20)) return TRUE;
    resource=AddFontMemResourceEx(storage+20,read-20,NULL,&fonts);
    if (resource && fonts==1) proof=(struct fixture_lease){sid,pid,tid,read-20,u32(storage+16)};
    else if (resource) DropFontFixtureLease();
    for (DWORD i=0;i<read;++i) ((volatile BYTE *)storage)[i]=0;
    return TRUE;
}
