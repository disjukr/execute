/* Registration-free guest WinRT path adapted from pinned Wine roapi.c and
 * ntdll/actctx.c, plus launch-scoped package registrations.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define COBJMACROS
#define CONST_VTABLE
#define _OLE32_
#include <windows.h>
#include <winternl.h>
#include <winstring.h>
#include <roapi.h>
#include <weakreference.h>
#include <activation.h>
#include <propidl.h>
#include <rpc.h>
#include <stdint.h>
#include <limits.h>
#include <stddef.h>

#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
#include "../../process/bulk.h"
#endif

static void *string_alloc(SIZE_T len) { return HeapAlloc(GetProcessHeap(),0,len); }
static void string_free(void *p) { HeapFree(GetProcessHeap(),0,p); }
static void *string_copy(void *dst,const void *src,SIZE_T bytes)
{
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    if (bytes>=256 && bulk_memory(BULK_MOVE,dst,(uintptr_t)src,bytes)) return dst;
#endif
    for (SIZE_T i=0;i<bytes;++i) ((BYTE *)dst)[i]=((const BYTE *)src)[i];
    return dst;
}
static const WCHAR *string_find_unit(const WCHAR *text,WCHAR ch,SIZE_T count)
{
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    if (count>=128) {
        unsigned r=bulk_memory(BULK_FIND_WORD,text,ch,count);
        if (r) return r>count ? NULL : text+(r-1);
    }
#endif
    for (SIZE_T i=0;i<count;++i) if (text[i]==ch) return text+i;
    return NULL;
}
#define TRACE(...) ((void)0)
#define malloc string_alloc
#define free string_free
#define memcpy string_copy
#define wmemchr string_find_unit
#include "wine-winstring.inc"
#undef wmemchr
#undef memcpy
#undef free
#undef malloc
#undef TRACE

#include "task-memory.h"
#include "guid-text.h"

static RPC_STATUS com_uuid_create(UUID *uuid)
{
    HMODULE rpc = GetModuleHandleW(L"rpcrt4.dll");
    if (!rpc) rpc = LoadLibraryW(L"rpcrt4.dll");
    RPC_STATUS (WINAPI *create)(UUID *) = rpc ? (void *)GetProcAddress(rpc, "UuidCreate") : NULL;
    return create ? create(uuid) : RPC_S_OUT_OF_RESOURCES;
}

#define UuidCreate com_uuid_create
#include "wine-com-create-guid.inc"
#undef UuidCreate

static void terminate_fail_fast(void)
{
    const DWORD status = 0xc0000602; /* STATUS_FAIL_FAST_EXCEPTION */
    TerminateProcess(GetCurrentProcess(), status);
    ExitProcess(status);
}

#ifndef EXECUTE_WINRT_APARTMENT_FIXTURE
/* The browser guest has no debugger or system error dialog. Use Wine
 * KernelBase's fail-fast termination path in that environment. */
#define FIXME(...) ((void)0)
void report_captured_error(HRESULT error);
typedef BOOL (WINAPI *winrt_stowed_reader)(void *,const void *,SIZE_T);
void report_stowed_error(HRESULT error,ULONG count,const void *const *entries,winrt_stowed_reader read);
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
BOOL WINAPI ExecuteReadWinRtError(void *,const void *,SIZE_T);
#define WINRT_STOWED_READER ExecuteReadWinRtError
#else
#define WINRT_STOWED_READER NULL
#endif
#define RaiseFailFastException(record, context, flags) terminate_fail_fast()
#include "wine-ro-fail-fast.inc"
#undef RaiseFailFastException
#undef WINRT_STOWED_READER
#undef FIXME
#endif

/* OleAut uses COM task memory itself. Resolve its ownership operations on
 * demand so the COMBASE loader has no eager dependency cycle. */
static FARPROC oleaut_lifetime_proc(const char *name)
{
    HMODULE oleaut = GetModuleHandleW(L"oleaut32.dll");
    if (!oleaut) oleaut = LoadLibraryW(L"oleaut32.dll");
    return oleaut ? GetProcAddress(oleaut, name) : NULL;
}

static void variant_free_string(BSTR string)
{
    if (!string) return;
    void (WINAPI *destroy)(BSTR) = (void *)oleaut_lifetime_proc("SysFreeString");
    if (destroy) destroy(string);
}

static HRESULT variant_destroy_safearray(SAFEARRAY *array)
{
    HRESULT (WINAPI *destroy)(SAFEARRAY *) = (void *)oleaut_lifetime_proc("SafeArrayDestroy");
    return destroy ? destroy(array) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}

static BSTR variant_alloc_string(const OLECHAR *str)
{
    BSTR (WINAPI *alloc)(const OLECHAR *) = (void *)oleaut_lifetime_proc("SysAllocString");
    return alloc ? alloc(str) : NULL;
}

static HRESULT variant_copy_array(SAFEARRAY *array, SAFEARRAY **out)
{
    HRESULT (WINAPI *copy)(SAFEARRAY *, SAFEARRAY **) = (void *)oleaut_lifetime_proc("SafeArrayCopy");
    return copy ? copy(array,out) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}

static void *variant_zero(void *dst, int value, SIZE_T count)
{
    for (SIZE_T i = 0; i < count; i++) ((BYTE *)dst)[i] = value;
    return dst;
}

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define SysFreeString variant_free_string
#define SafeArrayDestroy variant_destroy_safearray
#define memset variant_zero
static SIZE_T variant_len_a(const char *s) { SIZE_T n=0; while (s[n]) ++n; return n; }
static SIZE_T variant_len_w(const WCHAR *s) { SIZE_T n=0; while (s[n]) ++n; return n; }
#define lstrlenA variant_len_a
#define lstrlenW variant_len_w
#define CHARS_IN_GUID GUID_TEXT_UNITS
#include "wine-iid.inc"
#undef CHARS_IN_GUID
#define FIXME(...) ((void)0)
#define SysAllocString variant_alloc_string
#define SafeArrayCopy variant_copy_array
#define strlen lstrlenA
#define memcpy string_copy
#include "wine-propvariant-clear.inc"
#undef memcpy
#undef strlen
#undef lstrlenW
#undef lstrlenA
#undef SafeArrayCopy
#undef SysAllocString
#undef FIXME
#undef memset
#undef SafeArrayDestroy
#undef SysFreeString
#undef WARN
#undef TRACE

NTSYSAPI LONG NTAPI RtlFindActivationContextSectionString(ULONG,const GUID *,ULONG,
                                                        const UNICODE_STRING *,ACTCTX_SECTION_KEYED_DATA *);
NTSYSAPI void NTAPI RtlReleaseActivationContext(void *);

struct activatable_class_data { ULONG size, unk, module_len, module_offset, threading_model; };
C_ASSERT(sizeof(struct activatable_class_data)==20);
C_ASSERT(ACTIVATION_CONTEXT_SECTION_WINRT_ACTIVATABLE_CLASSES==12);

/* Per-thread nesting and mode, separate from broader COM apartment state.
 * One slot shared across guest threads, freed with the process. */
static volatile LONG apartment_slot=-1;
static volatile LONG main_sta_tid;
#if !defined(EXECUTE_WINRT_APARTMENT_FIXTURE) && !defined(EXECUTE_WINRT_PACKAGE_CATALOG)
static void clear_guest_context(void);
static void revoke_apartment_classes(DWORD);
#else
static void revoke_apartment_classes(DWORD apt) {}
#endif
#include "mta-usage.h"

static HRESULT enter_explicit_apartment(RO_INIT_TYPE mode)
{
    if (mode!=RO_INIT_SINGLETHREADED && mode!=RO_INIT_MULTITHREADED) return E_INVALIDARG;
    LONG slot=InterlockedCompareExchange(&apartment_slot,-1,-1);
    if (slot==-1) {
        DWORD candidate=TlsAlloc();
        if (candidate==TLS_OUT_OF_INDEXES) return E_OUTOFMEMORY;
        slot=InterlockedCompareExchange(&apartment_slot,(LONG)candidate,-1);
        if (slot==-1) slot=(LONG)candidate;
        else TlsFree(candidate);
    }
    uintptr_t state=(uintptr_t)TlsGetValue(slot);
    if (state && (state&1)!=(unsigned)mode) return RPC_E_CHANGED_MODE;
    if (state>UINTPTR_MAX-2) return E_OUTOFMEMORY;
    const BOOL new_mta=!state && mode==RO_INIT_MULTITHREADED;
    if (new_mta) {
        HRESULT status=guest_mta_thread_hold(MTA_HOLD_EXPLICIT,FALSE);
        if (FAILED(status)) return status;
    }
    if (!TlsSetValue(slot,(void *)(state ? state+2 : 2+(unsigned)mode))) {
        if (new_mta) guest_clear_mta_thread_holds(MTA_HOLD_EXPLICIT);
        return E_OUTOFMEMORY;
    }
    if (!state && mode==RO_INIT_SINGLETHREADED)
        InterlockedCompareExchange(&main_sta_tid,GetCurrentThreadId(),0);
    return state ? S_FALSE : S_OK;
}

static void leave_explicit_apartment(void)
{
    LONG slot=InterlockedCompareExchange(&apartment_slot,-1,-1);
    if (slot==-1) return;
    uintptr_t state=(uintptr_t)TlsGetValue(slot);
    if (!state || !TlsSetValue(slot,(void *)(state>=4 ? state-2 : 0)) || state>=4) return;
    guest_clear_mta_thread_holds(MTA_HOLD_EXPLICIT|MTA_HOLD_IMPLICIT);
    if (state==2) InterlockedCompareExchange(&main_sta_tid,0,GetCurrentThreadId());
#if !defined(EXECUTE_WINRT_APARTMENT_FIXTURE) && !defined(EXECUTE_WINRT_PACKAGE_CATALOG)
    if (!(state&1)) revoke_apartment_classes(GetCurrentThreadId());
    clear_guest_context();
#endif
}

static uintptr_t explicit_apartment_state(void)
{
    LONG slot=InterlockedCompareExchange(&apartment_slot,-1,-1);
    return slot<0 ? 0 : (uintptr_t)TlsGetValue(slot);
}

static uintptr_t effective_apartment_state(void)
{
    uintptr_t state=explicit_apartment_state();
    return state ? state : guest_has_mta() ? 3 : 0;
}

/* Wine's stub manager holds external references by controlling IUnknown.
 * The guest supports in-process objects only, with no remote connection
 * to disconnect on the last unlock. Never call into an object under lock. */
struct external_ref {
    IUnknown *identity;
    struct external_ref *next;
};
static SRWLOCK external_guard = SRWLOCK_INIT;
static struct external_ref *external_refs;

HRESULT WINAPI CoLockObjectExternal(IUnknown *object, BOOL lock, BOOL last_unlock_releases)
{
    static const IID unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    struct external_ref *entry;
    IUnknown *identity;
    if (!effective_apartment_state()) return CO_E_NOTINITIALIZED;
    if (!object) return E_INVALIDARG;
    HRESULT hr=IUnknown_QueryInterface(object,&unknown,(void **)&identity);
    if (FAILED(hr)) return hr;
    if (lock) {
        if (!(entry=CoTaskMemAlloc(sizeof(*entry)))) {
            IUnknown_Release(identity);
            return E_OUTOFMEMORY;
        }
        entry->identity=identity;
        AcquireSRWLockExclusive(&external_guard);
        entry->next=external_refs;
        external_refs=entry;
        ReleaseSRWLockExclusive(&external_guard);
    } else {
        AcquireSRWLockExclusive(&external_guard);
        struct external_ref **link=&external_refs;
        while (*link && (*link)->identity!=identity) link=&(*link)->next;
        if ((entry=*link)) *link=entry->next;
        ReleaseSRWLockExclusive(&external_guard);
        if (entry) {
            IUnknown_Release(entry->identity);
            CoTaskMemFree(entry);
        }
        IUnknown_Release(identity);
    }
    return S_OK;
}

/* No guest RPC proxy channel exists for a stubless method invocation. */
HRESULT WINAPI ObjectStublessClient3(void) { return RPC_E_DISCONNECTED; }
HRESULT WINAPI ObjectStublessClient4(void) { return RPC_E_DISCONNECTED; }

#if !defined(EXECUTE_WINRT_APARTMENT_FIXTURE) && !defined(EXECUTE_WINRT_PACKAGE_CATALOG)
#include "agile-reference.h"
#include "mta-spelling.h"
#include "class-registration.h"
#include "inproc-activation.h"
#include "property-value.h"
#include "guid-helper.h"
#include "geographic-region.h"
#include "application-data.h"
#define IID_IInspectable property_inspectable
#define IID_IActivationFactory property_factory
#define IID_IUnknown agile_unknown
#define IID_IAgileObject agile_marker
#define IsEqualGUID agile_same_guid
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#include "wine-api-information.inc"
#define FIXME(...) ((void)0)
#define memcpy string_copy
#define malloc string_alloc
#define calloc property_calloc
#define free string_free
#include "wine-application-languages.inc"
#include "wine-language.inc"
#include "wine-core-window.inc"
#include "wine-design-mode.inc"
#define IID_IWeakReference ui_settings_weak
#define IID_IWeakReferenceSource ui_settings_weak_source
static const IID ui_settings_weak={0x37,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID ui_settings_weak_source={0x38,0,0,{0xc0,0,0,0,0,0,0,0x46}};
#include "wine-ui-settings.inc"
#undef IID_IWeakReferenceSource
#undef IID_IWeakReference
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
#include "../../process/process-services.h"
unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
#endif
#include "core-application.h"
#undef free
#undef calloc
#undef malloc
#undef memcpy
#undef FIXME
#undef WARN
#undef TRACE
#undef IsEqualGUID
#undef IID_IAgileObject
#undef IID_IUnknown
#undef IID_IActivationFactory
#undef IID_IInspectable
#undef DEFINE_IINSPECTABLE_
#undef DEFINE_IINSPECTABLE
#include "com-context.h"
#include "initialize-spy.h"
#include "ole-clipboard.h"
#include "ole-drop.h"
#endif

/* Adapted from Wine combase/combase.c. USER is optional in a console
 * process. Keep the kernel wait path for MTA and for pure handle waits. */
HRESULT WINAPI CoWaitForMultipleHandles(DWORD flags, DWORD timeout, ULONG count, HANDLE *handles, DWORD *index)
{
    if (!index) return E_INVALIDARG;
    *index=0;
    if (!handles) return E_INVALIDARG;
    if (!count) return RPC_E_NO_SYNC;
    if (count>MAXIMUM_WAIT_OBJECTS) return E_INVALIDARG;
    const BOOL all=!!(flags&COWAIT_WAITALL),alertable=!!(flags&COWAIT_ALERTABLE);
    const uintptr_t apartment=explicit_apartment_state();
    DWORD start=GetTickCount();
    DWORD result;
    /* A message queue as an extra object in WAITALL would require a
     * message as well as every handle to signal. */
    HMODULE user=!all && count<MAXIMUM_WAIT_OBJECTS && apartment && !(apartment&1)
        ? GetModuleHandleW(L"user32.dll") : NULL;
    typedef DWORD (WINAPI *wait_fn)(DWORD,const HANDLE *,DWORD,DWORD,DWORD);
    wait_fn wait=user ? (wait_fn)GetProcAddress(user,"MsgWaitForMultipleObjectsEx") : NULL;
    if (!wait) result=WaitForMultipleObjectsEx(count,handles,all,timeout,alertable);
    else {
        BOOL (WINAPI *peek)(MSG *,HWND,UINT,UINT,UINT)=(void *)GetProcAddress(user,"PeekMessageW");
        BOOL (WINAPI *translate)(const MSG *)=(void *)GetProcAddress(user,"TranslateMessage");
        LRESULT (WINAPI *dispatch)(const MSG *)=(void *)GetProcAddress(user,"DispatchMessageW");
        void (WINAPI *post_quit)(int)=(void *)GetProcAddress(user,"PostQuitMessage");
        if (!peek || !translate || !dispatch || !post_quit) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
        BOOL quit=FALSE;
        int exit_code=0;
        DWORD mode=(alertable ? MWMO_ALERTABLE : 0) |
                   ((flags&COWAIT_INPUTAVAILABLE) ? MWMO_INPUTAVAILABLE : 0);
        for (;;) {
            DWORD elapsed=GetTickCount()-start;
            DWORD remaining=timeout==INFINITE ? INFINITE : elapsed>=timeout ? 0 : timeout-elapsed;
            result=wait(count,handles,remaining,QS_SENDMESSAGE|QS_ALLPOSTMESSAGE|QS_PAINT,mode);
            if (result!=WAIT_OBJECT_0+count) break;
            /* No apartment window in the guest. Observe posted input once
             * and leave normal application messages for the outer loop. */
            MSG msg;
            peek(&msg,NULL,0,0,PM_QS_POSTMESSAGE|PM_NOREMOVE|PM_NOYIELD);
            mode&=~MWMO_INPUTAVAILABLE;
            for (unsigned i=0;i<100;i++) {
                if (!peek(&msg,NULL,WM_DDE_FIRST,WM_DDE_LAST,PM_REMOVE|PM_NOYIELD) &&
                    !peek(&msg,NULL,0,0,PM_QS_PAINT|PM_QS_SENDMESSAGE|PM_REMOVE|PM_NOYIELD)) break;
                if (msg.message==WM_QUIT) { quit=TRUE; exit_code=msg.wParam; }
                else { translate(&msg); dispatch(&msg); }
            }
            if (timeout!=INFINITE && GetTickCount()-start>=timeout) {
                result=WaitForMultipleObjectsEx(count,handles,FALSE,0,alertable);
                break;
            }
        }
        if (quit) post_quit(exit_code);
    }
    if (result==WAIT_TIMEOUT) return RPC_S_CALLPENDING;
    if (result==WAIT_FAILED) return HRESULT_FROM_WIN32(GetLastError());
    *index=result;
    return S_OK;
}

#ifdef EXECUTE_WINRT_APARTMENT_FIXTURE
#include "apartment-fixture.h"
#else
/* Wine's explicit COM and WinRT initialization share the same per-thread
 * nesting and reject a change between the STA and MTA models. */
HRESULT WINAPI CoInitializeEx(void *reserved, DWORD model)
{
    (void)reserved;
#ifndef EXECUTE_WINRT_PACKAGE_CATALOG
    notify_spies(before_init,model,S_OK);
#endif
    HRESULT hr=enter_explicit_apartment(model & COINIT_APARTMENTTHREADED ?
        RO_INIT_SINGLETHREADED : RO_INIT_MULTITHREADED);
#ifndef EXECUTE_WINRT_PACKAGE_CATALOG
    hr=notify_spies(after_init,model,hr);
#endif
    return hr;
}

void WINAPI CoUninitialize(void)
{
#ifndef EXECUTE_WINRT_PACKAGE_CATALOG
    notify_spies(before_uninit,0,S_OK);
#endif
    leave_explicit_apartment();
#ifndef EXECUTE_WINRT_PACKAGE_CATALOG
    notify_spies(after_uninit,0,S_OK);
#endif
}

HRESULT WINAPI CoGetApartmentType(APTTYPE *type, APTTYPEQUALIFIER *qualifier)
{
    if (!type || !qualifier) return E_INVALIDARG;
    const uintptr_t state=explicit_apartment_state();
    const DWORD main_sta=(DWORD)InterlockedCompareExchange(&main_sta_tid,0,0);
    *qualifier=APTTYPEQUALIFIER_NONE;
    if (!state && guest_has_mta()) {
        *type=APTTYPE_MTA;
        *qualifier=APTTYPEQUALIFIER_IMPLICIT_MTA;
        return S_OK;
    }
    *type=!state ? APTTYPE_CURRENT : state&1 ? APTTYPE_MTA :
        GetCurrentThreadId()==main_sta ? APTTYPE_MAINSTA : APTTYPE_STA;
    return state ? S_OK : CO_E_NOTINITIALIZED;
}
#endif

/* Execute runs the application, never a XAML designer host. Both private
 * combase queries write a four-byte BOOL, unlike IDesignModeStatics. */
HRESULT WINAPI RoGetDesignMode(BOOL *enabled)
{
    if (!enabled) return E_INVALIDARG;
    *enabled=FALSE;
    return S_OK;
}

HRESULT WINAPI RoInitialize(RO_INIT_TYPE mode)
{
#ifdef EXECUTE_WINRT_APARTMENT_FIXTURE
    if (!apartment_fixture_is_owner()) return E_NOTIMPL;
#endif
#if !defined(EXECUTE_WINRT_APARTMENT_FIXTURE) && !defined(EXECUTE_WINRT_PACKAGE_CATALOG)
    if (mode==RO_INIT_SINGLETHREADED || mode==RO_INIT_MULTITHREADED)
        return CoInitializeEx(NULL,mode==RO_INIT_SINGLETHREADED ? COINIT_APARTMENTTHREADED : COINIT_MULTITHREADED);
#endif
    return enter_explicit_apartment(mode);
}

void WINAPI RoUninitialize(void)
{
#ifdef EXECUTE_WINRT_APARTMENT_FIXTURE
    if (!apartment_fixture_is_owner()) return;
#endif
#if !defined(EXECUTE_WINRT_APARTMENT_FIXTURE) && !defined(EXECUTE_WINRT_PACKAGE_CATALOG)
    CoUninitialize();
#else
    leave_explicit_apartment();
#endif
}

static HRESULT resolve_class(HSTRING classid, uintptr_t apartment, WCHAR path[MAX_PATH])
{
    ACTCTX_SECTION_KEYED_DATA data={.cbSize=sizeof(data)};
    UINT32 chars;
    LPCWSTR str=WindowsGetStringRawBuffer(classid,&chars);
    if (!chars || chars>=32767) return REGDB_E_CLASSNOTREG;
    for (UINT32 i=0;i<chars;++i) if (!str[i]) return E_INVALIDARG;
    UNICODE_STRING name={(USHORT)(chars*sizeof(WCHAR)),(USHORT)(chars*sizeof(WCHAR)),(WCHAR *)str};
    LONG status=RtlFindActivationContextSectionString(FIND_ACTCTX_SECTION_KEY_RETURN_HACTCTX,NULL,
                          ACTIVATION_CONTEXT_SECTION_WINRT_ACTIVATABLE_CLASSES,&name,&data);
    if ((ULONG)status==0xc0150008 || (ULONG)status==0xc0150001) return REGDB_E_CLASSNOTREG;
    if ((ULONG)status==0xc0000017) return E_OUTOFMEMORY;
    if (status) return E_FAIL;
    HRESULT hr=E_FAIL;
    const struct activatable_class_data *record=data.lpData;
    uintptr_t b=(uintptr_t)data.lpSectionBase,p=(uintptr_t)record;
    if (!data.hActCtx || !b || !p || data.ulDataFormatVersion!=1 || p<b ||
        p-b>data.ulSectionTotalLength || sizeof(*record)>data.ulSectionTotalLength-(p-b) ||
        (p-b)%_Alignof(struct activatable_class_data) || data.ulLength<sizeof(*record)) goto done;
    if (record->size!=sizeof(*record) || record->threading_model>2 || !record->module_len ||
        record->module_len%sizeof(WCHAR) || record->module_offset%sizeof(WCHAR) ||
        record->module_offset>data.ulSectionTotalLength ||
        (uint64_t)record->module_len+sizeof(WCHAR)>data.ulSectionTotalLength-record->module_offset ||
        record->module_len>=MAX_PATH*sizeof(WCHAR)) goto done;
    /* Wine section values: both=0, STA=1, MTA=2. No cross-mode marshaling. */
    if (record->threading_model && record->threading_model!=1+(apartment&1)) {
        hr=E_NOTIMPL;
        goto done;
    }
    unsigned len=record->module_len/sizeof(WCHAR);
    const WCHAR *module=(const WCHAR *)(b+record->module_offset);
    if (module[len] || len<5) goto done;
    /* Explicit relative DLL basename only, not a Windows device/path or another package. */
    for (unsigned i=0;i<len;++i) {
        WCHAR c=module[i];
        if (!c || c<32 || c==L'/' || c==L'\\' || c==L':' || c==L'<' ||
            c==L'>' || c==L'|' || c==L'?' || c==L'*' || c==L'"') goto done;
        path[i]=c;
    }
    if (path[len-4]!=L'.' || (path[len-3]|32)!=L'd' || (path[len-2]|32)!=L'l' || (path[len-1]|32)!=L'l') goto done;
    path[len]=0;
    hr=S_OK;
done:
    if (data.hActCtx) RtlReleaseActivationContext(data.hActCtx);
    return hr;
}

#if defined(EXECUTE_WINRT_PACKAGE_CATALOG) || defined(EXECUTE_WINRT_RUNTIME_CATALOG)
#include "package-catalog.h"
#endif

#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
#include "app-data-paths.h"
#include "compositor.h"
#include "composition-capabilities.h"
#include "ui-context.h"
#include "keyboard-capabilities.h"
#include "ui-content-root.h"
#include "dataexchange.h"
#include "application-view.h"
#include "display-information.h"
#include "power-manager.h"
#include "activity-request.h"
#include "user-statics.h"
#include "web-account.h"
#include "wine-memory-stream.inc"
#include "input-site.h"
#include "input-objects.h"
#include "core-text.h"
#include "activation-controller.h"
static HRESULT load_launch_catalog(void)
{
    if (current_package_catalog()) return S_OK;
    unsigned size=GuiRequest(NULL,GUI_PACKAGE_CLASS_CATALOG,0,NULL);
    if (!size) return S_FALSE;
    if (size>PACKAGE_CATALOG_LIMIT) return E_INVALIDARG;
    void *bytes=string_alloc(size);
    if (!bytes) return E_OUTOFMEMORY;
    HRESULT hr=GuiRequest(NULL,GUI_PACKAGE_CLASS_CATALOG,size,bytes)==size
        ? ExecuteInstallWinRtPackageCatalog(bytes,size) : E_FAIL;
    string_free(bytes);
    return hr==package_already_installed ? S_OK : hr;
}
#endif

#include "activation-registration.h"

HRESULT WINAPI RoGetActivationFactory(HSTRING classid,REFIID iid,void **out)
{
    if (out) *out=NULL;
    if (!iid || !out) return E_INVALIDARG;
    const uintptr_t explicit=explicit_apartment_state();
    HRESULT hr;
    if (!(explicit&1)) {
        if (!explicit && !guest_has_mta()) return CO_E_NOTINITIALIZED;
        hr=guest_mta_thread_hold(MTA_HOLD_IMPLICIT,!explicit);
        if (FAILED(hr)) return hr;
    }
    PFNGETACTIVATIONFACTORY callback=guest_factory_callback(classid);
    if (callback) {
        IActivationFactory *factory=NULL;
        hr=callback(classid,&factory);
        if (FAILED(hr)) return hr;
        if (!factory) return E_UNEXPECTED;
        hr=IActivationFactory_QueryInterface(factory,iid,out);
        IActivationFactory_Release(factory);
        return hr;
    }
    uintptr_t apartment=effective_apartment_state();
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    if (runtime_name_is(classid,L"Windows.Storage.Streams.DataWriter"))
        return IActivationFactory_QueryInterface(data_writer_activation_factory,iid,out);
    if (runtime_name_is(classid,L"Windows.Storage.Streams.Buffer"))
        return IActivationFactory_QueryInterface(buffer_activation_factory,iid,out);
    if (runtime_name_is(classid,L"Windows.Storage.Streams.InMemoryRandomAccessStream"))
        return IActivationFactory_QueryInterface(memory_stream_activation_factory,iid,out);
    if (runtime_name_is(classid,L"Windows.System.User")) return user_factory_query(&user_factory,iid,out);
    if (runtime_name_is(classid,app_data_paths_name)) return app_data_paths_query(&app_data_paths_factory,iid,out);
    if (runtime_name_is(classid,delegation_name)) return controller_query(&delegation_factory,iid,out);
    if (runtime_name_is(classid,text_constants_name))
        return composition_factory_for(text_constants_name,&text_constants_id,text_constants_methods,iid,out);
    if (runtime_name_is(classid,text_services_name))
        return composition_factory_for(text_services_name,&text_services_statics,text_services_factory,iid,out);
    if (runtime_name_is(classid,delivery_name)) return controller_query(&delivery_factory,iid,out);
    if (runtime_name_is(classid,controller_name)) return controller_query(&controller_factory,iid,out);
    if (runtime_name_is(classid,island_name))
        return composition_factory_for(island_name,&island_statics_id,island_statics_methods,iid,out);
    if (runtime_name_is(classid,island_environment_name))
        return composition_factory_for(island_environment_name,&environment_statics_id,environment_statics_methods,iid,out);
    if (runtime_name_is(classid,content_root_name))
        return composition_factory_for(content_root_name,&content_root_factory_id,content_root_factory_methods,iid,out);
    /* Once system InputHost owns the window, its controller and its sites
     * must share the same implementation and private interface layout. */
    if (!GetModuleHandleW(L"InputHost.dll")) {
        for (UINT i=0;i<ARRAYSIZE(input_types);i++) {
            const struct site_input_type *type=&input_types[i];
            if (runtime_name_is(classid,type->name))
                return composition_factory_for(type->name,&type->statics,site_input_statics_methods,iid,out);
        }
        if (runtime_name_is(classid,input_site_name) || runtime_name_is(classid,input_config_name))
            return input_site_query(runtime_name_is(classid,input_site_name) ?
                                    &input_site_factory : &input_config_factory,iid,out);
    }
    if (runtime_name_is(classid,activity_name)) return activity_query(&activity_statics,iid,out);
    if (runtime_name_is(classid,power_name)) return power_query(&power_statics,iid,out);
    if (runtime_name_is(classid,app_view_name) && (agile_same_guid(iid,&app_view_iid) ||
        agile_same_guid(iid,&app_view_statics2_iid) || agile_same_guid(iid,&app_view_interop_iid)))
        return app_view_query(&app_view_statics,iid,out);
    if (runtime_name_is(classid,dragdrop_name) && agile_same_guid(iid,&island_dragdrop_id))
        return composition_factory_for(dragdrop_name,&island_dragdrop_id,island_dragdrop_methods,iid,out);
    if (runtime_name_is(classid,dragdrop_name))
        return guest_dragdrop_factory(iid,out);
    if (runtime_name_is(classid,web_account_manager_name))
        return IActivationFactory_QueryInterface(&web_account_factory,iid,out);
#endif
#if !defined(EXECUTE_WINRT_APARTMENT_FIXTURE) && !defined(EXECUTE_WINRT_PACKAGE_CATALOG)
    if (runtime_name_is(classid,L"Windows.Foundation.PropertyValue"))
        return IActivationFactory_QueryInterface(&property_value_statics.IActivationFactory_iface,iid,out);
    if (runtime_name_is(classid,guid_helper_name)) return helper_query(NULL,iid,out);
    if (is_geographic_region(classid)) return region_query(&region_activation,iid,out);
    if (is_application_data(classid)) return settings_query(&settings_interfaces[settings_activation],iid,out);
    if (runtime_name_is(classid,L"Windows.Globalization.ApplicationLanguages"))
        return IActivationFactory_QueryInterface(&application_languages.IActivationFactory_iface,iid,out);
    if (runtime_name_is(classid,L"Windows.System.UserProfile.GlobalizationPreferences"))
        return IActivationFactory_QueryInterface(&userprofile_preferences.IActivationFactory_iface,iid,out);
    if (runtime_name_is(classid,language_name))
        return IActivationFactory_QueryInterface(&language_factory.IActivationFactory_iface,iid,out);
    if (runtime_name_is(classid,api_information_name))
        return IActivationFactory_QueryInterface(&api_information_statics.IActivationFactory_iface,iid,out);
    if (runtime_name_is(classid,dispatcher_queue_name))
        return IActivationFactory_QueryInterface(&dispatcherqueue_statics.IActivationFactory_iface,iid,out);
    if (runtime_name_is(classid,core_window_name))
        return IActivationFactory_QueryInterface(&corewindow_statics.IActivationFactory_iface,iid,out);
    if (runtime_name_is(classid,design_mode_name))
        return IActivationFactory_QueryInterface(&design_mode_statics.IActivationFactory_iface,iid,out);
    if (runtime_name_is(classid,keyboard_caps_name))
        return keyboard_caps_query(&keyboard_caps_factory,iid,out);
    if (runtime_name_is(classid,ui_settings_name))
        return IActivationFactory_QueryInterface(uisettings_factory,iid,out);
    if (runtime_name_is(classid,contrast_name))
        return IActivationFactory_QueryInterface(accessibilitysettings_factory,iid,out);
    if (runtime_name_is(classid,core_app_name))
        return IActivationFactory_QueryInterface(&core_app_factory.IActivationFactory_iface,iid,out);
#endif
    const WCHAR *resolved;
    WCHAR library[MAX_PATH],fullpath[MAX_PATH];
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    hr=load_launch_catalog();
    if (FAILED(hr)) return hr;
#endif
#if defined(EXECUTE_WINRT_PACKAGE_CATALOG) || defined(EXECUTE_WINRT_RUNTIME_CATALOG)
    struct package_catalog *snapshot=current_package_catalog();
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    /* System resource classes are platform registrations, separate from
     * the manifest classes in the package dependency graph. */
    if (snapshot && (runtime_name_is(classid,L"Windows.Foundation.Collections.Detail.Vector") ||
                     runtime_name_is(classid,L"Windows.Foundation.Collections.Detail.MarshalByValueValueSet") ||
                     runtime_name_is(classid,L"Windows.Foundation.Collections.PropertySet") ||
                     runtime_name_is(classid,L"Windows.Foundation.Collections.ValueSet") ||
                     runtime_name_is(classid,L"Windows.Foundation.Collections.StringMap"))) {
        resolved=L"C:\\Windows\\System32\\WinTypes.dll";
    } else if (snapshot && (runtime_name_is(classid,L"Windows.UI.ViewManagement.ApplicationView") ||
                            runtime_name_is(classid,L"Windows.UI.ViewManagement.UIViewSettings") ||
                            runtime_name_is(classid,L"Windows.Internal.Holographic.UI.HolographicViewProperties") ||
                            runtime_name_is(classid,L"Windows.System.Profile.AnalyticsInfo") ||
                            runtime_name_is(classid,L"Windows.UI.StartScreen.JumpList") ||
                            runtime_name_is(classid,L"Windows.UI.CustomMaterialProperties") ||
                            runtime_name_is(classid,L"Windows.UI.MaterialProperties"))) {
        resolved=L"C:\\Windows\\System32\\twinapi.appcore.dll";
    } else if (snapshot && (runtime_name_is(classid,L"Windows.System.Threading.ThreadPool") ||
                            runtime_name_is(classid,L"Windows.System.Threading.ThreadPoolTimer") ||
                            runtime_name_is(classid,L"Windows.System.Threading.Core.PreallocatedWorkItem") ||
                            runtime_name_is(classid,L"Windows.System.Threading.Core.SignalNotifier"))) {
        resolved=L"C:\\Windows\\System32\\threadpoolwinrt.dll";
    } else if (snapshot && runtime_name_is(classid,L"Windows.ApplicationModel.Package")) {
        resolved=L"C:\\Windows\\System32\\Windows.ApplicationModel.dll";
    } else if (snapshot && runtime_name_is(classid,L"Windows.Management.Policies.NamedPolicy")) {
        resolved=L"C:\\Windows\\System32\\Windows.Management.Workplace.dll";
    } else if (snapshot && (runtime_name_is(classid,L"Windows.Globalization.Calendar") ||
                            runtime_name_is(classid,L"Windows.Globalization.CalendarIdentifiers") ||
                            runtime_name_is(classid,L"Windows.Globalization.ClockIdentifiers") ||
                            runtime_name_is(classid,L"Windows.Globalization.Collation.CharacterGroupings") ||
                            runtime_name_is(classid,L"Windows.Globalization.CurrencyAmount") ||
                            runtime_name_is(classid,L"Windows.Globalization.CurrencyIdentifiers") ||
                            runtime_name_is(classid,L"Windows.Globalization.DateTimeFormatting.DateTimeFormatter") ||
                            runtime_name_is(classid,L"Windows.Globalization.GeographicRegion") ||
                            runtime_name_is(classid,L"Windows.Globalization.NumberFormatting.CurrencyFormatter") ||
                            runtime_name_is(classid,L"Windows.Globalization.NumberFormatting.DecimalFormatter") ||
                            runtime_name_is(classid,L"Windows.Globalization.NumberFormatting.IncrementNumberRounder") ||
                            runtime_name_is(classid,L"Windows.Globalization.NumberFormatting.NumeralSystemTranslator") ||
                            runtime_name_is(classid,L"Windows.Globalization.NumberFormatting.PercentFormatter") ||
                            runtime_name_is(classid,L"Windows.Globalization.NumberFormatting.PermilleFormatter") ||
                            runtime_name_is(classid,L"Windows.Globalization.NumberFormatting.SignificantDigitsNumberRounder") ||
                            runtime_name_is(classid,L"Windows.Globalization.NumeralSystemIdentifiers"))) {
        resolved=L"C:\\Windows\\System32\\Windows.Globalization.dll";
    } else if (snapshot && runtime_name_is(classid,L"Windows.Globalization.Fonts.LanguageFontGroup")) {
        resolved=L"C:\\Windows\\System32\\Windows.Globalization.Fontgroups.dll";
    } else if (snapshot && runtime_name_is(classid,L"Windows.Graphics.Display.DisplayInformation")) {
        resolved=L"C:\\Windows\\System32\\Windows.Graphics.dll";
    } else if (snapshot && (runtime_name_is(classid,L"Windows.Foundation.Diagnostics.LoggingFields") ||
                            runtime_name_is(classid,L"Windows.Foundation.Diagnostics.LoggingChannel") ||
                            runtime_name_is(classid,L"Windows.Foundation.Diagnostics.LoggingChannelOptions"))) {
        resolved=L"C:\\Windows\\System32\\WinRtTracing.dll";
    } else if (runtime_name_is(classid,compositor_name) || runtime_name_is(classid,caps_name) ||
               runtime_name_is(classid,ui_context_name) || runtime_name_is(classid,composition_path_name) ||
               runtime_name_is(classid,source_parameter_name) ||
               (snapshot && runtime_namespace_is(classid,L"Windows.UI.Composition."))) {
        resolved=L"dcomp.dll";
    } else if (snapshot && (runtime_name_is(classid,L"Windows.UI.Core.ComponentDisplayInformation") ||
                            runtime_name_is(classid,L"Windows.UI.Core.Private.DesktopWindowContentBridge") ||
                            runtime_name_is(classid,L"Windows.UI.Input.PointerPoint") ||
                            runtime_name_is(classid,L"Windows.UI.Input.GestureRecognizer") ||
                            runtime_name_is(classid,L"Windows.UI.Core.CoreWindowResizeManager") ||
                            runtime_name_is(classid,L"Windows.UI.Core.CoreCursor") ||
                            runtime_name_is(classid,L"Windows.UI.Core.CoreDispatcher"))) {
        resolved=L"C:\\Windows\\System32\\Windows.UI.dll";
    } else if (snapshot && runtime_namespace_is(classid,L"Windows.UI.Internal.Input.")) {
        if (runtime_name_is(classid,L"Windows.UI.Internal.Input.InteractiveObjectDeviceManager"))
            resolved=L"C:\\Windows\\System32\\Windows.UI.dll";
        else if (runtime_name_is(classid,L"Windows.UI.Internal.Input.EyeControlApp") ||
                 runtime_name_is(classid,L"Windows.UI.Internal.Input.EyeControlUI"))
            resolved=L"C:\\Windows\\System32\\Windows.UI.Core.TextInput.dll";
        else resolved=L"C:\\Windows\\System32\\InputHost.dll";
    } else if (snapshot && runtime_name_is(classid,L"Windows.System.MemoryManager")) {
        resolved=L"C:\\Windows\\System32\\rmclient.dll";
    } else if (snapshot && (runtime_namespace_is(classid,L"Windows.UI.Xaml.") ||
                            runtime_name_is(classid,L"Windows.UI.ColorHelper") ||
                            runtime_name_is(classid,L"Windows.UI.Colors") ||
                            runtime_name_is(classid,L"Windows.UI.Text.FontWeights"))) {
        resolved=L"C:\\Windows\\System32\\Windows.UI.Xaml.dll";
    } else if (runtime_name_is(classid,L"Windows.Foundation.Uri")) {
        resolved=snapshot ? L"C:\\Windows\\System32\\urlmon.dll" : L"urlmon.dll";
    } else if (runtime_name_is(classid,L"Windows.Globalization.Spelling.Internal.Facility") ||
               runtime_name_is(classid,L"Windows.Internal.Spelling.RoamingDictionary") ||
               runtime_name_is(classid,L"Windows.Internal.Spelling.RoamingDictionaryManager")) {
        resolved=L"C:\\Windows\\System32\\MsSpellCheckingFacility.dll";
    } else if (snapshot && runtime_name_is(classid,L"WindowsUdk.Foundation.Metadata.ApiInformation")) {
        resolved=L"C:\\Windows\\System32\\windowsudk.shellcommon.dll";
    } else if (snapshot && (runtime_name_is(classid,L"Windows.ApplicationModel.Resources.Core.ResourceManager") ||
                     runtime_name_is(classid,L"Windows.ApplicationModel.Resources.Core.ResourceContext") ||
                     runtime_name_is(classid,L"Windows.ApplicationModel.Resources.ResourceLoader"))) {
        resolved=L"C:\\Windows\\System32\\MrmCoreR.dll";
    } else
#endif
    if (snapshot) {
        /* The installed, launch-specific catalog is authoritative for this
         * process. Unknown/blocked classes have no registry or SxS fallback. */
        hr=lookup_package_class(snapshot,classid,apartment,&resolved);
        if (FAILED(hr)) return hr;
    } else
#endif
    {
        hr=resolve_class(classid,apartment,library);
        if (FAILED(hr)) return hr;
        /* For this capsule, the registered basename is only relative to the
         * opted-in EXE directory, not cwd or a general package search. */
        DWORD length=GetModuleFileNameW(NULL,fullpath,MAX_PATH);
        if (length<3 || length>=MAX_PATH || fullpath[1]!=L':' || fullpath[2]!=L'\\')
            return E_NOTIMPL;
        while (length && fullpath[length-1]!=L'\\') --length;
        unsigned i=0;
        do {
            if (length+i>=MAX_PATH) return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
            fullpath[length+i]=library[i];
        } while (library[i++]);
        resolved=fullpath;
    }
    /* Modules remain mapped for the lifetime of the guest process. */
    HMODULE module=LoadLibraryW(resolved);
    PFNGETACTIVATIONFACTORY get=module ?
        (PFNGETACTIVATIONFACTORY)GetProcAddress(module,"DllGetActivationFactory") : NULL;
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    if (!get && runtime_name_is(classid,composition_path_name))
        return composition_factory_for(composition_path_name,&path_factory_id,path_factory_methods,iid,out);
    if (!get && runtime_name_is(classid,source_parameter_name))
        return composition_factory_for(source_parameter_name,&source_factory_id,parameter_factory_methods,iid,out);
    if (!get && runtime_name_is(classid,ui_context_name))
        return ui_context_query(&ui_context_factory,iid,out);
    if (!get && runtime_name_is(classid,caps_name))
        return caps_query(&caps_factory,iid,out);
    if (!get && runtime_name_is(classid,compositor_name))
        return compositor_query(&compositor_factory,iid,out);
#endif
    if (!module) return HRESULT_FROM_WIN32(GetLastError());
    if (!get) return E_FAIL;
    IActivationFactory *factory=NULL;
    hr=get(classid,&factory);
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    if (hr==CLASS_E_CLASSNOTAVAILABLE && snapshot && runtime_namespace_is(classid,L"Windows.UI.Xaml.")) {
        /* XAML splits its namespace among several platform factories. */
        static const WCHAR *const libraries[]={
            L"C:\\Windows\\System32\\Windows.UI.Xaml.Controls.dll",
            L"C:\\Windows\\System32\\Windows.UI.Xaml.Phone.dll"
        };
        for (unsigned i=0;i<ARRAYSIZE(libraries) && hr==CLASS_E_CLASSNOTAVAILABLE;i++) {
            HMODULE other=LoadLibraryW(libraries[i]);
            PFNGETACTIVATIONFACTORY fallback=other ?
                (PFNGETACTIVATIONFACTORY)GetProcAddress(other,"DllGetActivationFactory") : NULL;
            if (fallback) hr=fallback(classid,&factory);
        }
    }
#endif
    if (FAILED(hr)) return hr;
    if (!factory) return E_UNEXPECTED;
    hr=IActivationFactory_QueryInterface(factory,iid,out);
    IActivationFactory_Release(factory);
#ifdef EXECUTE_WINRT_RUNTIME_CATALOG
    if (hr==S_OK && *out && snapshot && agile_same_guid(iid,&display_statics_id) &&
        runtime_name_is(classid,L"Windows.Graphics.Display.DisplayInformation"))
        return adapt_display((IInspectable **)out,&display_statics_id,&display_statics.base);
#endif
    if (FAILED(hr)) *out=NULL;
    return hr;
}

HRESULT WINAPI RoActivateInstance(HSTRING classid,IInspectable **out)
{
    static const IID iid={0x00000035,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    if (!out) return E_POINTER;
    *out=NULL;
    IActivationFactory *factory=NULL;
    HRESULT hr=RoGetActivationFactory(classid,&iid,(void **) &factory);
    if (SUCCEEDED(hr)) {
        hr=IActivationFactory_ActivateInstance(factory,out);
        IActivationFactory_Release(factory);
        if (FAILED(hr)) *out=NULL;
        else if (!*out) return E_UNEXPECTED;
    }
    return hr;
}

/* COMBASE ordinal 110. Windows.UI installs the dispatcher on its STA. */
HRESULT WINAPI CoSetMessageDispatcher(IUnknown *dispatcher)
{
#if defined(EXECUTE_WINRT_APARTMENT_FIXTURE) || defined(EXECUTE_WINRT_PACKAGE_CATALOG)
    return E_NOTIMPL;
#else
    uintptr_t state=explicit_apartment_state();
    if (!state) return CO_E_NOTINITIALIZED;
    if (state&1) return RPC_E_WRONG_THREAD;
    struct guest_com_context *context=get_guest_context();
    if (!context) return E_OUTOFMEMORY;
    if (dispatcher) IUnknown_AddRef(dispatcher);
    IUnknown *previous=context->dispatcher;
    context->dispatcher=dispatcher;
    if (previous) IUnknown_Release(previous);
    return S_OK;
#endif
}

/* COMBASE ordinals 86-88. Windows.UI supplies separate opaque storage
 * for nested dispatcher loops. No external COM call queue is attached. */
struct process_events_frame { DWORD thread; };
void WINAPI CoBeginProcessEvents(struct process_events_frame *frame)
{
    frame->thread=GetCurrentThreadId();
}
void WINAPI CoEndProcessEvents(struct process_events_frame *frame)
{
    frame->thread=0;
}
DWORD WINAPI CoMsgWaitInProcessEvents(struct process_events_frame *frame,DWORD count,
                                      const HANDLE *handles,DWORD timeout,DWORD mask,DWORD flags)
{
    if (!frame || frame->thread!=GetCurrentThreadId()) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return WAIT_FAILED;
    }
    HMODULE user=GetModuleHandleW(L"user32.dll");
    typedef DWORD (WINAPI *wait_fn)(DWORD,const HANDLE *,DWORD,DWORD,DWORD);
    wait_fn wait=user ? (wait_fn)GetProcAddress(user,"MsgWaitForMultipleObjectsEx") : NULL;
    if (!wait) { SetLastError(ERROR_PROC_NOT_FOUND); return WAIT_FAILED; }
    return wait(count,handles,timeout,mask,flags);
}

#if !defined(EXECUTE_WINRT_APARTMENT_FIXTURE) && !defined(EXECUTE_WINRT_PACKAGE_CATALOG)
/* Drain main-view launch on its dispatcher before the first blocking wait.
 * Consume it before invoking handlers so that a nested pump cannot repeat it. */
BOOL WINAPI RoIsASTAWorkScheduledAtPriorityOrHigher(INT priority)
{
    return (DWORD)InterlockedCompareExchange(&view_owner,0,0)==GetCurrentThreadId() &&
           InterlockedCompareExchange(&launch_pending,0,0);
}
void WINAPI CoHandlePriorityEventsFromMessagePump(void)
{
    if ((DWORD)InterlockedCompareExchange(&view_owner,0,0)==GetCurrentThreadId() &&
        InterlockedExchange(&launch_pending,0)) {
        typed_event_handlers_notify(&view_handlers,&main_view,&launch_objects[0]);
        typed_event_handlers_notify(&splash_handlers,&splash_screen,NULL);
        release_typed_handlers(&splash_handlers);
    }
}
#endif
