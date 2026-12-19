/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Read the guest's per-user connection settings. Network I/O has no transport. */
#define _WINHTTP_INTERNAL_
#include <windows.h>
#include <winhttp.h>

#define TRACE(...) ((void)0)
#define memset __builtin_memset
#define malloc(size) HeapAlloc(GetProcessHeap(),0,size)
#define free(p) do { if (p) HeapFree(GetProcessHeap(),0,p); } while (0)
#include "wine-proxy.inc"

/* Guest-local session state. As in Wine's winhttp/session.c the handles
 * are opaque and callbacks are made without the handle lock held. */
struct object_header {
    struct object_header *next;
    HINTERNET handle;
    WINHTTP_STATUS_CALLBACK callback;
    DWORD notify_mask,access,flags;
    DWORD resolve,connect,send,receive;
    WCHAR *agent,*proxy,*bypass;
};
static SRWLOCK session_lock=SRWLOCK_INIT;
static struct object_header *sessions;
static ULONG_PTR next_session;

static struct object_header *grab_object(HINTERNET handle)
{
    AcquireSRWLockExclusive(&session_lock);
    for (struct object_header *s=sessions;s;s=s->next) if (s->handle==handle) return s;
    ReleaseSRWLockExclusive(&session_lock);
    return NULL;
}
static void release_object(struct object_header *s)
{
    ReleaseSRWLockExclusive(&session_lock);
}
static SIZE_T http_chars(LPCWSTR text)
{
    SIZE_T n=0;
    if (text) while (text[n]) n++;
    return n;
}
static BOOL http_string(LPCWSTR text,WCHAR **dest)
{
    if (!text) return TRUE;
    *dest=malloc((http_chars(text)+1)*sizeof(WCHAR));
    if (!*dest) return FALSE;
    for (SIZE_T i=0;;i++) if (!((*dest)[i]=text[i])) break;
    return TRUE;
}
static void free_session(struct object_header *s)
{
    free(s->agent);
    free(s->proxy);
    free(s->bypass);
    free(s);
}

HINTERNET WINAPI WinHttpOpen(LPCWSTR agent,DWORD access,LPCWSTR proxy,LPCWSTR bypass,DWORD flags)
{
    if ((access!=WINHTTP_ACCESS_TYPE_DEFAULT_PROXY && access!=WINHTTP_ACCESS_TYPE_NO_PROXY &&
         access!=WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY && access!=WINHTTP_ACCESS_TYPE_NAMED_PROXY) ||
        (access==WINHTTP_ACCESS_TYPE_NAMED_PROXY && (!proxy || !*proxy)) || (flags&~WINHTTP_FLAG_ASYNC)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    struct object_header *s=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*s));
    if (!s || !http_string(agent,&s->agent) || !http_string(proxy,&s->proxy) || !http_string(bypass,&s->bypass)) {
        if (s) free_session(s);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    s->access=access;
    s->flags=flags;
    s->connect=20000;
    s->send=s->receive=30000;
    AcquireSRWLockExclusive(&session_lock);
    HINTERNET handle=s->handle=(HINTERNET)++next_session;
    s->next=sessions;
    sessions=s;
    release_object(s);
    SetLastError(ERROR_SUCCESS);
    return handle;
}

BOOL WINAPI WinHttpCloseHandle(HINTERNET handle)
{
    AcquireSRWLockExclusive(&session_lock);
    struct object_header **p=&sessions;
    while (*p && (*p)->handle!=handle) p=&(*p)->next;
    struct object_header *s=*p;
    if (s) *p=s->next;
    release_object(s);
    if (!s) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    if (s->callback && (s->notify_mask&WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING))
        s->callback(handle,0,WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING,&handle,sizeof(handle));
    free_session(s);
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}

BOOL WINAPI WinHttpSetTimeouts(HINTERNET handle,int resolve,int connect,int send,int receive)
{
    if (resolve< -1 || connect< -1 || send< -1 || receive< -1) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    struct object_header *s=grab_object(handle);
    if (!s) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    s->resolve=max(0,resolve);
    s->connect=connect;
    s->send=max(0,send);
    s->receive=max(0,receive);
    release_object(s);
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}

BOOL WINAPI WinHttpQueryOption(HINTERNET handle,DWORD option,void *out,DWORD *size)
{
    if (!size) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    struct object_header *s=grab_object(handle);
    if (!s) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    DWORD value=0,needed=sizeof(value),error=0;
    switch (option) {
    case WINHTTP_OPTION_HANDLE_TYPE: value=WINHTTP_HANDLE_TYPE_SESSION; break;
    case WINHTTP_OPTION_RESOLVE_TIMEOUT: value=s->resolve; break;
    case WINHTTP_OPTION_CONNECT_TIMEOUT: value=s->connect; break;
    case WINHTTP_OPTION_SEND_TIMEOUT: value=s->send; break;
    case WINHTTP_OPTION_RECEIVE_TIMEOUT: value=s->receive; break;
    case WINHTTP_OPTION_USER_AGENT: needed=(1+http_chars(s->agent))*sizeof(WCHAR); break;
    default: error=ERROR_WINHTTP_INVALID_OPTION;
    }
    if (!error) {
        if (!out || *size<needed) error=ERROR_INSUFFICIENT_BUFFER;
        else if (option==WINHTTP_OPTION_USER_AGENT) {
            WCHAR *text=out;
            for (DWORD i=0;i<needed/2;i++) text[i]=s->agent ? s->agent[i] : 0;
            needed-=sizeof(WCHAR);
        } else *(DWORD *)out=value;
        *size=needed;
    }
    release_object(s);
    SetLastError(error);
    return !error;
}

/* The virtual desktop does not expose a PAC service or a WinHTTP
 * transport. In particular, never fall back to the host proxy settings. */
BOOL WINAPI WinHttpGetProxyForUrl(HINTERNET handle,LPCWSTR url,WINHTTP_AUTOPROXY_OPTIONS *options,WINHTTP_PROXY_INFO *out)
{
    if (!url || !options || !out) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    struct object_header *s=grab_object(handle);
    if (s) release_object(s);
    SetLastError(!s ? ERROR_INVALID_HANDLE : options->dwFlags&WINHTTP_AUTOPROXY_AUTO_DETECT ?
                 ERROR_WINHTTP_AUTODETECTION_FAILED : ERROR_WINHTTP_AUTO_PROXY_SERVICE_ERROR);
    return FALSE;
}
HINTERNET WINAPI WinHttpConnect(HINTERNET handle,LPCWSTR server,INTERNET_PORT port,DWORD reserved)
{
    if (!server || reserved) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    struct object_header *s=grab_object(handle);
    if (s) release_object(s);
    SetLastError(s ? ERROR_WINHTTP_CANNOT_CONNECT : ERROR_INVALID_HANDLE);
    return NULL;
}
#define FIXME(...) ((void)0)
#include "wine-functions.inc"
