/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* WinINet on the offline desktop. There is no dialler, host
 * network interface or socket provider to establish a route through. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#ifdef _WIN64
#include <shlwapi.h>
#include <wctype.h>
#endif
#include <stdint.h>
#undef DECLSPEC_IMPORT
#define DECLSPEC_IMPORT
#include <wininet.h>

BOOL WINAPI InternetCheckConnectionW(LPCWSTR url,DWORD flags,DWORD reserved)
{
    /* Wine's InternetCheckConnectionW failure path. Never launch a host
     * command or open a host connection on behalf of the guest. */
    SetLastError(ERROR_NOT_CONNECTED);
    return FALSE;
}
BOOL WINAPI InternetCheckConnectionA(LPCSTR url,DWORD flags,DWORD reserved)
{
    return InternetCheckConnectionW(NULL,flags,reserved);
}
DWORD WINAPI InternetAttemptConnect(DWORD reserved)
{
    return reserved ? ERROR_INVALID_PARAMETER : ERROR_NOT_CONNECTED;
}
BOOL WINAPI InternetGetConnectedState(DWORD *status,DWORD reserved)
{
    if (reserved) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (status) *status=INTERNET_CONNECTION_OFFLINE;
    return FALSE;
}

/* Keep Wine's table, recursive handle invalidation, reference counts, A/W
 * callbacks and option dispatch. HTTP sessions and request objects are local
 * until a send is attempted. The browser guest has no HTTP transport. */
#include "wine-list.h"
#include "wine-wininet-types.inc"

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)
#define FIXME(...) ((void)0)
#define INTERNET_SetLastError SetLastError
/* Changing proxy settings cannot leave pooled connections on this desktop. */
#define collect_connections(mode) ((void)0)
static CRITICAL_SECTION WININET_cs={.LockCount=-1};
BOOL WININET_Release(object_header_t *info);
static void INTERNET_SendCallback(object_header_t *obj,DWORD_PTR context,DWORD status,void *info,DWORD length)
{
    if (context && obj->lpfnStatusCB)
        obj->lpfnStatusCB(obj->hInternet,context,status,info,length);
}

static DWORD query_global_option(DWORD option,void *buffer,DWORD *size,BOOL unicode)
{
    if (option!=INTERNET_OPTION_CONNECTED_STATE) return ERROR_INTERNET_INVALID_OPTION;
    if (!size) return ERROR_INVALID_PARAMETER;
    if (!buffer || *size<sizeof(DWORD)) {
        *size=sizeof(DWORD);
        return ERROR_INSUFFICIENT_BUFFER;
    }
    *(DWORD *)buffer=INTERNET_STATE_DISCONNECTED;
    *size=sizeof(DWORD);
    return ERROR_SUCCESS;
}
static void *allocate_zero(size_t count,size_t size)
{
    if (size && count>SIZE_MAX/size) return NULL;
    return HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,count*size);
}
static void *clear_bytes(void *ptr,int value,size_t count)
{
    BYTE *bytes=ptr;
    for (size_t i=0;i<count;++i) bytes[i]=value;
    return ptr;
}
#define calloc allocate_zero
#define realloc(p,size) HeapReAlloc(GetProcessHeap(),0,p,size)
#define free(p) HeapFree(GetProcessHeap(),0,p)
#define memset clear_bytes
#include "wine-wininet.inc"
#undef calloc
#undef realloc
#undef free
#undef memset

#ifdef _WIN64
#include "wine-wininet-headers.inc"
#endif
typedef struct {
    object_header_t hdr;
    object_header_t *parent;
#ifdef _WIN64
    CRITICAL_SECTION headers_section;
    HTTPHEADERW *custHeaders;
    DWORD nCustHeaders;
#endif
} offline_object;
#ifdef _WIN64
typedef offline_object http_request_t;
#define wcsdup _wcsdup
#define wcsicmp _wcsicmp
#include "wine-wininet-request.inc"
#ifndef ERROR_INTERNET_SEC_CERT_WEAK_SIGNATURE
#define ERROR_INTERNET_SEC_CERT_WEAK_SIGNATURE (INTERNET_ERROR_BASE + 62)
#endif

/* Wine dialogs.c policy for a desktop without an interactive WinINet
 * credential/certificate prompt. An offline request has no HTTP status. */
DWORD WINAPI InternetErrorDlg(HWND window,HINTERNET handle,DWORD error,DWORD flags,void **data)
{
    BOOL silent=flags&FLAGS_ERROR_UI_FLAGS_NO_UI;
    BOOL filter=flags&FLAGS_ERROR_UI_FILTER_FOR_ERRORS;
    if (!window && !silent) return ERROR_INVALID_HANDLE;
    if (handle) {
        object_header_t *obj=get_handle_object(handle);
        if (!obj) return ERROR_INVALID_HANDLE;
        BOOL request=obj->htype==WH_HHTTPREQ;
        WININET_Release(obj);
        if (!request) return ERROR_SUCCESS;
    }
    switch (error) {
    case ERROR_SUCCESS:
        if (!filter) return ERROR_SUCCESS;
        /* fall through */
    case ERROR_INTERNET_INCORRECT_PASSWORD:
        return handle ? ERROR_SUCCESS : ERROR_INVALID_PARAMETER;
    case ERROR_INTERNET_CLIENT_AUTH_CERT_NEEDED:
    case ERROR_INTERNET_INSERT_CDROM:
        return handle ? ERROR_CANCELLED : ERROR_INVALID_PARAMETER;
    case ERROR_HTTP_COOKIE_NEEDS_CONFIRMATION:
        return silent ? ERROR_HTTP_COOKIE_DECLINED : ERROR_CANCELLED;
    case ERROR_INTERNET_HTTPS_TO_HTTP_ON_REDIR:
    case ERROR_INTERNET_CHG_POST_IS_NON_SECURE:
        return silent ? ERROR_SUCCESS : ERROR_CANCELLED;
    case ERROR_INTERNET_HTTP_TO_HTTPS_ON_REDIR:
    case ERROR_INTERNET_POST_IS_NON_SECURE:
        return ERROR_SUCCESS;
    case ERROR_INTERNET_SEC_CERT_ERRORS:
    case ERROR_INTERNET_SEC_CERT_CN_INVALID:
    case ERROR_INTERNET_SEC_CERT_DATE_INVALID:
    case ERROR_INTERNET_INVALID_CA:
    case ERROR_INTERNET_SEC_CERT_REV_FAILED:
    case ERROR_INTERNET_SEC_CERT_WEAK_SIGNATURE:
    case ERROR_HTTP_REDIRECT_NEEDS_CONFIRMATION:
    case ERROR_INTERNET_BAD_AUTO_PROXY_SCRIPT:
    case ERROR_INTERNET_UNABLE_TO_DOWNLOAD_SCRIPT:
    case ERROR_INTERNET_MIXED_SECURITY:
    case ERROR_INTERNET_HTTPS_HTTP_SUBMIT_REDIR:
        return ERROR_CANCELLED;
    default:
        return filter ? ERROR_SUCCESS : ERROR_CANCELLED;
    }
}
#endif
static void destroy_object(object_header_t *obj)
{
#ifdef _WIN64
    if (obj->htype==WH_HHTTPREQ) {
        http_request_t *req=(http_request_t *)obj;
        while (req->nCustHeaders) HTTP_DeleteCustomHeader(req,req->nCustHeaders-1);
        free(req->custHeaders);
        DeleteCriticalSection(&req->headers_section);
    }
#endif
    object_header_t *parent=((offline_object *)obj)->parent;
    if (parent) WININET_Release(parent);
}
static DWORD query_option(object_header_t *obj,DWORD option,void *buffer,DWORD *size,BOOL unicode)
{
    if (!size) return ERROR_INVALID_PARAMETER;
    if (!buffer || *size<sizeof(DWORD)) {
        *size=sizeof(DWORD);
        return ERROR_INSUFFICIENT_BUFFER;
    }
    if (option==INTERNET_OPTION_HANDLE_TYPE) {
        *(DWORD *)buffer=obj->htype;
        *size=sizeof(DWORD);
        return ERROR_SUCCESS;
    }
    return INET_QueryOption(obj,option,buffer,size,unicode);
}
static DWORD read_response(object_header_t *obj,void *buffer,DWORD size,DWORD *read,DWORD flags,DWORD_PTR context)
{
    *read=0;
    return obj->htype==WH_HHTTPREQ ? ERROR_INTERNET_INCORRECT_HANDLE_STATE : ERROR_INTERNET_INCORRECT_HANDLE_TYPE;
}
static DWORD write_body(object_header_t *obj,const void *buffer,DWORD size,DWORD *written)
{
    if (!written) return ERROR_INVALID_PARAMETER;
    *written=0;
    return obj->htype==WH_HHTTPREQ ? ERROR_INTERNET_INCORRECT_HANDLE_STATE : ERROR_INVALID_HANDLE;
}
static DWORD available(object_header_t *obj,DWORD *bytes,DWORD flags,DWORD_PTR context)
{
    if (!bytes) return ERROR_INVALID_PARAMETER;
    *bytes=0;
    return obj->htype==WH_HHTTPREQ ? ERROR_INTERNET_INCORRECT_HANDLE_STATE : ERROR_INTERNET_INCORRECT_HANDLE_TYPE;
}
static const object_vtbl_t offline_vtbl={
    .Destroy=destroy_object,.QueryOption=query_option,.SetOption=INET_SetOption,.ReadFile=read_response,
    .WriteFile=write_body,.QueryDataAvailable=available,
};

static HINTERNET open_child(HINTERNET handle,WH_TYPE parent_type,WH_TYPE type,DWORD flags,DWORD_PTR context)
{
    object_header_t *parent=get_handle_object(handle);
    if (!parent || parent->htype!=parent_type) {
        if (parent) WININET_Release(parent);
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
    EnterCriticalSection(&WININET_cs);
    offline_object *obj=parent->valid_handle ? alloc_object(parent,&offline_vtbl,sizeof(*obj)) : NULL;
    if (!obj) {
        DWORD error=parent->valid_handle ? ERROR_OUTOFMEMORY : ERROR_INVALID_HANDLE;
        LeaveCriticalSection(&WININET_cs);
        WININET_Release(parent);
        SetLastError(error);
        return NULL;
    }
    obj->parent=parent;
    obj->hdr.htype=type;
#ifdef _WIN64
    if (type==WH_HHTTPREQ) InitializeCriticalSection(&obj->headers_section);
#endif
    obj->hdr.dwContext=context;
    obj->hdr.dwFlags=flags;
    list_add_head(&parent->children,&obj->hdr.entry);
    HINTERNET created=obj->hdr.hInternet;
    LeaveCriticalSection(&WININET_cs);
    INTERNET_SendCallback(parent,context,INTERNET_STATUS_HANDLE_CREATED,&created,sizeof(created));
    return created;
}
static HINTERNET open_session(DWORD access,const void *proxy,DWORD flags)
{
    if (access==INTERNET_OPEN_TYPE_PROXY && !proxy) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    offline_object *obj=alloc_object(NULL,&offline_vtbl,sizeof(*obj));
    if (!obj) {
        SetLastError(ERROR_OUTOFMEMORY);
        return NULL;
    }
    obj->hdr.htype=WH_HINIT;
    obj->hdr.dwFlags=flags;
    SetLastError(ERROR_SUCCESS);
    return obj->hdr.hInternet;
}
HINTERNET WINAPI InternetOpenA(LPCSTR agent,DWORD access,LPCSTR proxy,LPCSTR bypass,DWORD flags)
{ return open_session(access,proxy,flags); }
HINTERNET WINAPI InternetOpenW(LPCWSTR agent,DWORD access,LPCWSTR proxy,LPCWSTR bypass,DWORD flags)
{ return open_session(access,proxy,flags); }

static HINTERNET open_connection(HINTERNET handle,BOOL has_name,DWORD service,DWORD flags,DWORD_PTR context)
{
    if (!has_name || service!=INTERNET_SERVICE_HTTP) {
        SetLastError(!has_name ? ERROR_INVALID_PARAMETER : ERROR_INTERNET_DISCONNECTED);
        return NULL;
    }
    return open_child(handle,WH_HINIT,WH_HHTTPSESSION,flags,context);
}
HINTERNET WINAPI InternetConnectA(HINTERNET h,LPCSTR host,INTERNET_PORT port,LPCSTR user,LPCSTR password,
                                  DWORD service,DWORD flags,DWORD_PTR context)
{ return open_connection(h,host && *host,service,flags,context); }
HINTERNET WINAPI InternetConnectW(HINTERNET h,LPCWSTR host,INTERNET_PORT port,LPCWSTR user,LPCWSTR password,
                                  DWORD service,DWORD flags,DWORD_PTR context)
{ return open_connection(h,host && *host,service,flags,context); }
HINTERNET WINAPI HttpOpenRequestA(HINTERNET h,LPCSTR verb,LPCSTR path,LPCSTR version,LPCSTR referrer,
                                  LPCSTR *accept,DWORD flags,DWORD_PTR context)
{ return open_child(h,WH_HHTTPSESSION,WH_HHTTPREQ,flags,context); }
HINTERNET WINAPI HttpOpenRequestW(HINTERNET h,LPCWSTR verb,LPCWSTR path,LPCWSTR version,LPCWSTR referrer,
                                  LPCWSTR *accept,DWORD flags,DWORD_PTR context)
{ return open_child(h,WH_HHTTPSESSION,WH_HHTTPREQ,flags,context); }

static BOOL no_response(HINTERNET handle,DWORD error)
{
    object_header_t *obj=get_handle_object(handle);
    if (!obj) error=ERROR_INVALID_HANDLE;
    else {
        if (obj->htype!=WH_HHTTPREQ) error=ERROR_INTERNET_INCORRECT_HANDLE_TYPE;
        WININET_Release(obj);
    }
    SetLastError(error);
    return FALSE;
}
BOOL WINAPI HttpSendRequestA(HINTERNET h,LPCSTR headers,DWORD count,void *body,DWORD size)
{ return no_response(h,ERROR_INTERNET_DISCONNECTED); }
BOOL WINAPI HttpSendRequestW(HINTERNET h,LPCWSTR headers,DWORD count,void *body,DWORD size)
{ return no_response(h,ERROR_INTERNET_DISCONNECTED); }
/* No upload stream is opened when transport setup fails. */
BOOL WINAPI HttpSendRequestExW(HINTERNET h,INTERNET_BUFFERSW *in,INTERNET_BUFFERSW *out,
                               DWORD flags,DWORD_PTR context)
{ return no_response(h,ERROR_INTERNET_DISCONNECTED); }
BOOL WINAPI HttpEndRequestW(HINTERNET h,INTERNET_BUFFERSW *out,DWORD flags,DWORD_PTR context)
{
    if (out) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return no_response(h,ERROR_INTERNET_INCORRECT_HANDLE_STATE);
}
BOOL WINAPI HttpQueryInfoA(HINTERNET h,DWORD level,void *buffer,DWORD *size,DWORD *index)
{ return no_response(h,ERROR_HTTP_HEADER_NOT_FOUND); }
BOOL WINAPI HttpQueryInfoW(HINTERNET h,DWORD level,void *buffer,DWORD *size,DWORD *index)
{ return no_response(h,ERROR_HTTP_HEADER_NOT_FOUND); }

BOOL WINAPI InternetSetOptionW(HINTERNET handle,DWORD option,void *buffer,DWORD size)
{
    object_header_t *obj=get_handle_object(handle);
    DWORD error=ERROR_INVALID_HANDLE;
    if (obj) {
        if (option!=INTERNET_OPTION_CONTEXT_VALUE) error=INET_SetOption(obj,option,buffer,size);
        else if (!buffer || size!=sizeof(DWORD_PTR)) error=ERROR_INVALID_PARAMETER;
        else {
            obj->dwContext=*(DWORD_PTR *)buffer;
            error=ERROR_SUCCESS;
        }
        WININET_Release(obj);
    }
    if (error) SetLastError(error);
    return !error;
}
BOOL WINAPI InternetSetOptionA(HINTERNET h,DWORD option,void *buffer,DWORD size)
{ return InternetSetOptionW(h,option,buffer,size); }
#undef InternetSetStatusCallback
INTERNET_STATUS_CALLBACK WINAPI InternetSetStatusCallback(HINTERNET h,INTERNET_STATUS_CALLBACK cb)
{ return InternetSetStatusCallbackA(h,cb); }

#ifdef _WIN64
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define wcsnicmp _wcsnicmp
static WCHAR *find_character(const WCHAR *str,WCHAR ch,size_t length)
{
    for (size_t i=0;i<length;i++) if (str[i]==ch) return (WCHAR *)(str+i);
    return NULL;
}
#define wmemchr find_character
#include "wine-wininet-url.inc"
#endif
