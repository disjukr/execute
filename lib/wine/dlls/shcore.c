/* Guest bindings for Wine Shcore's memory stream.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define _CRTBLD
#define COBJMACROS
#define CONST_VTABLE
#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <initguid.h>
#include <objidl.h>
#include <shobjidl.h>
#include <shellscalingapi.h>
#define _SHLWAPI_
#define IUnknown_AtomicRelease sdk_IUnknown_AtomicRelease
#define SHAnsiToUnicode sdk_SHAnsiToUnicode
#define SHUnicodeToAnsi sdk_SHUnicodeToAnsi
#include <shlwapi.h>
#undef SHUnicodeToAnsi
#undef SHAnsiToUnicode
#undef IUnknown_AtomicRelease
#include "../../process/process-services.h"

unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);

static LONG shell_counter(unsigned index,unsigned action,LONG value)
{
    unsigned result;
    if (index>=59) index=59;
    if (GuiRequest((HWND)(ULONG_PTR)((index<<2)|action),GUI_SHELL_COUNTER,value,&result))
        return result;
    /* Standalone guests without a desktop server have one process. */
    static LONG counters[59], fallback;
    if (index>=59) return InterlockedIncrement(&fallback);
    switch (action) {
    case 1: return InterlockedIncrement(counters+index);
    case 2: return InterlockedDecrement(counters+index);
    case 3: return InterlockedExchange(counters+index,value);
    default: return InterlockedCompareExchange(counters+index,0,0);
    }
}

LONG WINAPI SHGlobalCounterGetValue(unsigned index) { return shell_counter(index,0,0); }
LONG WINAPI SHGlobalCounterIncrement(unsigned index) { return shell_counter(index,1,0); }
LONG WINAPI SHGlobalCounterDecrement(unsigned index) { return shell_counter(index,2,0); }
void WINAPI SHGlobalCounterSetValue(unsigned index,LONG value) { shell_counter(index,3,value); }

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)

static void *stream_alloc(size_t size)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size ? size : 1);
}

static void stream_free(void *ptr)
{
    HeapFree(GetProcessHeap(), 0, ptr);
}

/* The stream can shrink to zero while retaining an allocated backing buffer. */
static void *stream_recalloc(void *ptr, size_t count, size_t size)
{
    void *resized;
    if (size && count > SIZE_MAX / size) return NULL;
    size *= count;
    if (!ptr) return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size ? size : 1);
    resized = HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, ptr, size ? size : 1);
    if (resized && !size) *(BYTE *)resized = 0;
    return resized;
}

#define malloc stream_alloc
#define free stream_free
#define _recalloc stream_recalloc
#define FIXME(...) ((void)0)
#define OS_WIN32SORGREATER OS_WINDOWS
#define OS_WIN2000ORGREATER_ALT 4
#include "wine-shcore.inc"
#undef FIXME
#include "wine-shcore-memory-stream.inc"
#include "shcore-shared-buffer-stream.h"

static SIZE_T guest_wide_length(const WCHAR *source)
{
    const WCHAR *end = source;
    while (*end) ++end;
    return end - source;
}

__declspec(dllimport) BOOL WINAPI SetProcessDpiAwarenessInternal(DPI_AWARENESS);

static BOOL GetProcessDpiAwarenessInternal(HANDLE process,DPI_AWARENESS *value)
{
    if (!value) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    DPI_AWARENESS_CONTEXT context=GetDpiAwarenessContextForProcess(process ? process : GetCurrentProcess());
    if (!context) return FALSE;
    *value=GetAwarenessFromDpiAwarenessContext(context);
    if (*value!=DPI_AWARENESS_INVALID) return TRUE;
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}

static BOOL GetDpiForMonitorInternal(HMONITOR monitor, MONITOR_DPI_TYPE type, UINT *x, UINT *y)
{
    MONITORINFO info;
    info.cbSize = sizeof(info);
    if (!x || !y || (unsigned)type > MDT_RAW_DPI || !GetMonitorInfoW(monitor,&info)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (type != MDT_EFFECTIVE_DPI) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    /* The guest monitor has effective desktop DPI. No panel measurements
     * enter the browser transport. */
    *x = *y = GetDpiForSystem();
    return TRUE;
}

#define lstrlenW guest_wide_length
#define CoTaskMemAlloc(size) HeapAlloc(GetProcessHeap(),0,size)
#define FIXME(...) ((void)0)
#include "wine-shcore-desktop.inc"
#undef FIXME

/* SHCore ordinal 265 obtains the HWND through ICoreWindowInterop. The
 * resource manager also asks for the desktop scale before a window exists. */
struct core_window_interop {
    const struct {
        HRESULT (WINAPI *query)(void *,REFIID,void **);
        ULONG (WINAPI *add_ref)(void *);
        ULONG (WINAPI *release)(void *);
        HRESULT (WINAPI *get_window)(void *,HWND *);
    } *vtbl;
};

static DEVICE_SCALE_FACTOR scale_from_dpi(UINT dpi)
{
    return (DEVICE_SCALE_FACTOR)((dpi*100+48)/96);
}

HRESULT WINAPI GetScaleFactorForMonitor(HMONITOR monitor, DEVICE_SCALE_FACTOR *scale)
{
    UINT x, y;
    if (!scale) return E_POINTER;
    /* A failed monitor query must still leave a usable resource scale. */
    *scale=SCALE_100_PERCENT;
    HRESULT hr=GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&x,&y);
    if (SUCCEEDED(hr)) *scale=scale_from_dpi(x);
    return hr;
}

HRESULT WINAPI GetScaleFactorForWindow(HWND hwnd, DEVICE_SCALE_FACTOR *scale)
{
    if (!scale) return E_POINTER;
    *scale=SCALE_100_PERCENT;
    UINT dpi=hwnd ? GetDpiForWindow(hwnd) : GetDpiForSystem();
    if (!dpi) return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    *scale=scale_from_dpi(dpi);
    return S_OK;
}

HRESULT WINAPI GetScaleFactorForCoreWindow(IUnknown *window, DEVICE_SCALE_FACTOR *scale)
{
    static const GUID iid={0x45d64a29,0xa63e,0x4cb6,{0xb4,0x98,0x57,0x81,0xd2,0x98,0xcb,0x4f}};
    HWND hwnd=NULL;
    if (!scale) return E_POINTER;
    *scale=SCALE_100_PERCENT;
    if (window) {
        struct core_window_interop *interop;
        HRESULT hr=IUnknown_QueryInterface(window,&iid,(void **)&interop);
        if (FAILED(hr)) return hr;
        hr=interop->vtbl->get_window(interop,&hwnd);
        interop->vtbl->release(interop);
        if (FAILED(hr)) return hr;
    }
    return GetScaleFactorForWindow(hwnd,scale);
}

#include "wine-shcore-file-stream.inc"
#include "wine-shcore-registry.inc"

/* Wine RegGetValueW implements the common type, expansion and clearing
 * flags. Only missing keys/values fall through to the machine hive. */
LSTATUS WINAPI SHRegGetValueFromHKCUHKLM(LPCWSTR path,LPCWSTR name,SRRF flags,DWORD *type,void *data,DWORD *size)
{
    DWORD capacity=size ? *size : 0;
    if (flags&~(SRRF_RT_ANY|SRRF_NOEXPAND|SRRF_ZEROONFAILURE|SRRF_RM_NORMAL)) return ERROR_NOT_SUPPORTED;
    flags&=~SRRF_RM_NORMAL;
    LSTATUS status=RegGetValueW(HKEY_CURRENT_USER,path,name,flags,type,data,size);
    if (status!=ERROR_FILE_NOT_FOUND && status!=ERROR_PATH_NOT_FOUND) return status;
    if (size) *size=capacity;
    return RegGetValueW(HKEY_LOCAL_MACHINE,path,name,flags,type,data,size);
}

BOOL WINAPI SHRegGetBoolValueFromHKCUHKLM(LPCWSTR path,LPCWSTR name,BOOL fallback)
{
    union { WCHAR text[MAX_PATH+1]; DWORD dword; ULONGLONG qword; } data;
    DWORD type=0,size=MAX_PATH*sizeof(WCHAR);
    if (!SHRegGetValueFromHKCUHKLM(path,name,SRRF_RT_ANY,&type,&data,&size)) {
        if (type==REG_DWORD && size==sizeof(DWORD)) return !!data.dword;
        if (type==REG_QWORD && size==sizeof(ULONGLONG)) return !!data.qword;
        if (type==REG_BINARY && size>=sizeof(DWORD)) return !!data.dword;
        if ((type==REG_SZ || type==REG_EXPAND_SZ) && !(size%sizeof(WCHAR)) && size<=MAX_PATH*sizeof(WCHAR)) {
            static const WCHAR *const values[]={L"yes",L"true",L"1",L"no",L"false",L"0"};
            data.text[size/sizeof(WCHAR)]=0;
            for (UINT j=0;j<6;j++)
                if (CompareStringOrdinal(data.text,-1,values[j],-1,TRUE)==CSTR_EQUAL) return j<3;
        }
    }
    return fallback;
}
#undef CoTaskMemAlloc
#undef lstrlenW

static INIT_ONCE thread_ref_once = INIT_ONCE_STATIC_INIT;
static DWORD thread_ref_index = TLS_OUT_OF_INDEXES;
static IUnknown *process_ref;

static BOOL CALLBACK initialize_thread_ref(PINIT_ONCE once, PVOID parameter, PVOID *context)
{
    (void)once;
    (void)parameter;
    (void)context;
    thread_ref_index = TlsAlloc();
    return thread_ref_index != TLS_OUT_OF_INDEXES;
}

static DWORD thread_ref_tls(void)
{
    if (!InitOnceExecuteOnce(&thread_ref_once, initialize_thread_ref, NULL, NULL))
        return TLS_OUT_OF_INDEXES;
    return thread_ref_index;
}

#include "wine-shcore-thread.inc"
#include "shcore-scale.h"

static LONG shell_context_id;
DWORD WINAPI SHTaskPoolGetUniqueContext(void)
{
    return InterlockedIncrement(&shell_context_id);
}

/* Reuse is optional. Guest shell tasks run in independent apartments. */
void WINAPI SHTaskPoolAllowThreadReuse(void)
{
}

/* IComPoolTask submissions without a cancellation handle. Wine's shell
 * worker supplies the COM apartment and owns the work until Run returns. */
struct shell_pool_task {
    struct {
        IUnknownVtbl base;
        HRESULT (WINAPI *run)(struct shell_pool_task *);
    } const *vtbl;
};

static DWORD WINAPI run_shell_task(void *context)
{
    struct shell_pool_task *task=context;
    HRESULT hr=task->vtbl->run(task);
    IUnknown_Release((IUnknown *)task);
    return hr;
}

HRESULT WINAPI SHTaskPoolQueueTask(DWORD pool,DWORD apartment,DWORD priority,DWORD flags,
                                   struct shell_pool_task *task,void **ticket)
{
    if (!task) return E_INVALIDARG;
    if (ticket) *ticket=NULL;
    if (ticket || flags || pool!=3 || apartment!=2) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    IUnknown_AddRef((IUnknown *)task);
    if (SHCreateThread(run_shell_task,task,CTF_COINIT,NULL)) return S_OK;
    DWORD error=GetLastError();
    IUnknown_Release((IUnknown *)task);
    return error ? HRESULT_FROM_WIN32(error) : E_FAIL;
}

/* The guest uses Wine's immutable default feature state. A subscription
 * owns its callback and context until cancelled, with no initial event. */
struct feature_subscription {
    FEATURE_STATE_CHANGE_CALLBACK *callback;
    void *context;
};

void WINAPI SubscribeFeatureStateChangeNotification(FEATURE_STATE_CHANGE_SUBSCRIPTION *out,
    FEATURE_STATE_CHANGE_CALLBACK *callback, void *context)
{
    if (!out) return;
    *out = NULL;
    if (!callback) return;
    struct feature_subscription *entry = stream_alloc(sizeof(*entry));
    if (!entry) return;
    entry->callback = callback;
    entry->context = context;
    *out = (FEATURE_STATE_CHANGE_SUBSCRIPTION)entry;
}

void WINAPI UnsubscribeFeatureStateChangeNotification(FEATURE_STATE_CHANGE_SUBSCRIPTION subscription)
{
    stream_free(subscription);
}

/* The virtual desktop has no GUID-indexed shell policy provider. Named
 * registry policy lookups are handled separately by SHRestrictionLookup. */
DWORD WINAPI SHWindowsPolicy(const GUID *policy)
{
    return 0;
}

HRESULT WINAPI SHWindowsPolicyGetValue(const GUID *policy,void *value,DWORD *bytes)
{
    if (!policy || !bytes) return E_INVALIDARG;
    return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
}

/* No per-application compatibility layers are installed in the guest. */
BOOL WINAPI IsAppCompatModeEnabled(UINT mode)
{
    return FALSE;
}

/* The SHCore variant of Wine's SHRegGetCLSIDKeyW takes a separate access
 * mask. Only per-user shell registrations use the Explorer prefix. */
HRESULT WINAPI SHRegGetCLSIDKey(REFGUID id,LPCWSTR subkey,BOOL user,BOOL create,REGSAM access,HKEY *out)
{
    static const WCHAR user_root[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\CLSID\\";
    static const WCHAR classes_root[]=L"CLSID\\";
    WCHAR key[300];
    if (!out || !id) return E_INVALIDARG;
    *out=NULL;
    unsigned n=user ? ARRAYSIZE(user_root)-1 : ARRAYSIZE(classes_root)-1;
    memcpy(key,user ? user_root : classes_root,n*sizeof(WCHAR));
    if (StringFromGUID2(id,key+n,39)!=39) return E_INVALIDARG;
    n+=38;
    if (subkey) {
        key[n++]=L'\\';
        while (*subkey) {
            if (n>=ARRAYSIZE(key)-1) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
            key[n++]=*subkey++;
        }
        key[n]=0;
    }
    HKEY root=user ? HKEY_CURRENT_USER : HKEY_CLASSES_ROOT;
    LONG status=create ? RegCreateKeyExW(root,key,0,NULL,0,access,NULL,out,NULL)
                       : RegOpenKeyExW(root,key,0,access,out);
    return HRESULT_FROM_WIN32(status);
}

HRESULT WINAPI IUnknown_RemoveBackReferences(IUnknown *object)
{
    IObjectWithBackReferences *refs=NULL;
    if (!object) return E_FAIL;
    HRESULT hr=IUnknown_QueryInterface(object,&IID_IObjectWithBackReferences,(void **)&refs);
    if (SUCCEEDED(hr)) {
        hr=IObjectWithBackReferences_RemoveBackReferences(refs);
        IObjectWithBackReferences_Release(refs);
    }
    return hr;
}
