/* WTS process information for the local guest session.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define WIN32_NO_STATUS
#include <windows.h>
#include <winternl.h>
#include <wtsapi32.h>
#include <lmcons.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <stddef.h>
#include <string.h>

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define malloc(n) HeapAlloc(GetProcessHeap(),0,(n))
#define wcscpy(dst,src) memcpy((dst),(src),(lstrlenW(src)+1)*sizeof(WCHAR))
#define free(p) ((void)((p) && HeapFree(GetProcessHeap(),0,(p))))
BOOL WINAPI WTSEnumerateProcessesExW(HANDLE,DWORD *,DWORD,WCHAR **,DWORD *);
#include "wine-functions.inc"

/* Guest processes have the same immutable user SID. Read it once for
 * the snapshot, avoiding a process and token open for each row. */
static DWORD current_user(BYTE *storage,PSID *sid)
{
    HANDLE token;
    DWORD size;
    if (!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token)) return 0;
    BOOL ok=GetTokenInformation(token,TokenUser,storage,sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE,&size);
    CloseHandle(token);
    if (!ok) return 0;
    *sid=((TOKEN_USER *)storage)->User.Sid;
    return GetLengthSid(*sid);
}

static SYSTEM_PROCESS_INFORMATION *next_process(SYSTEM_PROCESS_INFORMATION *entry)
{
    return entry->NextEntryOffset ? (void *)((BYTE *)entry+entry->NextEntryOffset) : NULL;
}

static BOOL enumerate(HANDLE server,DWORD *level,DWORD session,void **out,DWORD *count,BOOL ansi)
{
    if (!out || !count || !level) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *out=NULL;
    *count=0;
    if (server!=WTS_CURRENT_SERVER_HANDLE || *level) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (session==WTS_CURRENT_SESSION && !ProcessIdToSessionId(GetCurrentProcessId(),&session)) return FALSE;

    ULONG size=4096,needed;
    SYSTEM_PROCESS_INFORMATION *snapshot;
    for (;;) {
        snapshot=HeapAlloc(GetProcessHeap(),0,size);
        if (!snapshot) { SetLastError(ERROR_OUTOFMEMORY); return FALSE; }
        NTSTATUS status=NtQuerySystemInformation(SystemProcessInformation,snapshot,size,&needed);
        if (!status) break;
        free(snapshot);
        if (status!=STATUS_INFO_LENGTH_MISMATCH || needed<=size) {
            SetLastError(RtlNtStatusToDosError(status));
            return FALSE;
        }
        size=needed;
    }

    DWORD n=0;
    SIZE_T bytes=0;
    SYSTEM_PROCESS_INFORMATION *p;
    for (p=snapshot;p;p=next_process(p)) {
        if (session!=WTS_ANY_SESSION && session!=p->SessionId) continue;
        n++;
        /* The supported ANSI tables have at most two bytes per WCHAR. */
        bytes+=sizeof(WTS_PROCESS_INFOW)+p->ImageName.Length+sizeof(WCHAR);
    }
    if (!n) { free(snapshot); return TRUE; }
    union { TOKEN_USER user; BYTE data[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE]; } user;
    PSID sid;
    DWORD sid_bytes=current_user(user.data,&sid);
    if (!sid_bytes) { free(snapshot); return FALSE; }
    WTS_PROCESS_INFOW *info=HeapAlloc(GetProcessHeap(),0,bytes+sid_bytes);
    if (!info) {
        free(snapshot);
        SetLastError(ERROR_OUTOFMEMORY);
        return FALSE;
    }
    BYTE *user_sid=(BYTE *)(info+n),*dst=user_sid+sid_bytes;
    memcpy(user_sid,sid,sid_bytes);
    DWORD i=0;
    for (p=snapshot;p;p=next_process(p)) {
        if (session!=WTS_ANY_SESSION && session!=p->SessionId) continue;
        info[i].SessionId=p->SessionId;
        info[i].ProcessId=(DWORD)(ULONG_PTR)p->UniqueProcessId;
        info[i].pUserSid=user_sid;
        info[i].pProcessName=(WCHAR *)dst;
        if (ansi) {
            if (p->ImageName.Length) {
                int len=WideCharToMultiByte(CP_ACP,0,p->ImageName.Buffer,p->ImageName.Length/sizeof(WCHAR),
                                           (char *)dst,p->ImageName.Length,NULL,NULL);
                if (!len) { free(info); free(snapshot); return FALSE; }
                dst+=len;
            }
            *dst++=0;
        } else {
            if (p->ImageName.Length) memcpy(dst,p->ImageName.Buffer,p->ImageName.Length);
            dst+=p->ImageName.Length;
            *(WCHAR *)dst=0;
            dst+=sizeof(WCHAR);
        }
        i++;
    }
    free(snapshot);
    *out=info;
    *count=n;
    return TRUE;
}
BOOL WINAPI WTSEnumerateProcessesExW(HANDLE server,DWORD *level,DWORD session,WCHAR **info,DWORD *count)
{
    return enumerate(server,level,session,(void **)info,count,FALSE);
}
BOOL WINAPI WTSEnumerateProcessesExA(HANDLE server,DWORD *level,DWORD session,char **info,DWORD *count)
{
    return enumerate(server,level,session,(void **)info,count,TRUE);
}
BOOL WINAPI WTSEnumerateProcessesA(HANDLE server,DWORD reserved,DWORD version,WTS_PROCESS_INFOA **info,DWORD *count)
{
    if (reserved || version!=1) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    DWORD level=0;
    return WTSEnumerateProcessesExA(server,&level,WTS_ANY_SESSION,(char **)info,count);
}

/* The local desktop stays connected. Keep notification registrations on
 * the target window, so they expire automatically when it is destroyed. */
static const WCHAR session_property[]=L"Execute.WTS.SessionNotification";

BOOL WINAPI WTSRegisterSessionNotificationEx(HANDLE server,HWND hwnd,DWORD flags)
{
    if (server!=WTS_CURRENT_SERVER_HANDLE || flags>NOTIFY_FOR_ALL_SESSIONS) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!IsWindow(hwnd)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    return SetPropW(hwnd,session_property,ULongToHandle(1+flags));
}
BOOL WINAPI WTSRegisterSessionNotification(HWND hwnd,DWORD flags)
{
    return WTSRegisterSessionNotificationEx(WTS_CURRENT_SERVER_HANDLE,hwnd,flags);
}
BOOL WINAPI WTSUnRegisterSessionNotificationEx(HANDLE server,HWND hwnd)
{
    if (server!=WTS_CURRENT_SERVER_HANDLE) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!IsWindow(hwnd)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (RemovePropW(hwnd,session_property)) return TRUE;
    SetLastError(ERROR_NOT_FOUND);
    return FALSE;
}
BOOL WINAPI WTSUnRegisterSessionNotification(HWND hwnd)
{
    return WTSUnRegisterSessionNotificationEx(WTS_CURRENT_SERVER_HANDLE,hwnd);
}
