/* SPDX-License-Identifier: LGPL-2.1-or-later
 * In-process COM servers, apartments and callbacks share the PE32 ABI. */
#define _OLE32_
#define _OLEAUT32_
#define INITGUID
#define CONST_VTABLE
#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <rpc.h>
#include <roapi.h>
#include <winstring.h>
#include <appmodel.h>
#include <stdint.h>
#include <limits.h>
#include "../winrt/task-memory.h"

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
static CRITICAL_SECTION classes_lock={.LockCount=-1};
static DWORD next_cookie;
static struct registered_class {
    struct registered_class *next;
    CLSID clsid;
    DWORD context,cookie,apartment;
    IUnknown *object;
    LONG refs;
} *classes;

static HRESULT current_apartment(DWORD *id)
{
    APTTYPE type;
    APTTYPEQUALIFIER qualifier;
    HRESULT hr=CoGetApartmentType(&type,&qualifier);
    if (SUCCEEDED(hr)) *id=type==APTTYPE_MTA ? 0 : GetCurrentThreadId();
    return hr;
}
static struct registered_class *find_class(REFCLSID id,DWORD context,DWORD apartment)
{
    for (struct registered_class *p=classes;p;p=p->next) {
        if (!(context&p->context) || p->apartment!=apartment) continue;
        UINT i=0;
        while (i<sizeof(*id) && ((const BYTE *)id)[i]==((const BYTE *)&p->clsid)[i]) ++i;
        if (i==sizeof(*id)) return p;
    }
    return NULL;
}
static void release_class(struct registered_class *p)
{
    if (InterlockedDecrement(&p->refs)) return;
    IUnknown_Release(p->object);
    HeapFree(GetProcessHeap(),0,p);
}
/* Keep COM apartments, callbacks, and the controlling IUnknown entirely
 * in PE32, including the vtable borrowed by CoGetContextToken. */
static void revoke_apartment_classes(DWORD apartment)
{
    struct registered_class *revoked=NULL;
    EnterCriticalSection(&classes_lock);
    struct registered_class **link=&classes;
    while (*link) {
        struct registered_class *p=*link;
        if (p->apartment!=apartment) { link=&p->next; continue; }
        *link=p->next;
        p->next=revoked;
        revoked=p;
    }
    LeaveCriticalSection(&classes_lock);
    while (revoked) {
        struct registered_class *next=revoked->next;
        release_class(revoked);
        revoked=next;
    }
}
static void *string_alloc(SIZE_T len) { return HeapAlloc(GetProcessHeap(),0,len); }
static void string_free(void *p) { HeapFree(GetProcessHeap(),0,p); }
#include "wine-list.h"
#include "../winrt/apartment-state.h"
#include "../winrt/agile-reference.h"
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#include "../winrt/com-context.h"
#include "../winrt/initialize-spy.h"
#include "../winrt/apartment-api.h"
#include "wine-ro-init32.inc"
#include "../winrt/activation-registration.h"
#include "../winrt/ole-clipboard.h"
#include "../winrt/ole-drop.h"
HRESULT WINAPI CoInitialize(void *reserved) { return CoInitializeEx(reserved,COINIT_APARTMENTTHREADED); }
#define TRACE(...) ((void)0)

HRESULT WINAPI CoRegisterClassObject(REFCLSID id,IUnknown *object,DWORD context,DWORD flags,DWORD *cookie)
{
    if (!id || !object || !cookie) return E_INVALIDARG;
    DWORD apartment;
    HRESULT hr=current_apartment(&apartment);
    if (FAILED(hr)) return hr;
    *cookie=0;
    if (flags&REGCLS_MULTIPLEUSE) context|=CLSCTX_INPROC_SERVER;
    struct registered_class *p=HeapAlloc(GetProcessHeap(),0,sizeof(*p));
    if (!p) return E_OUTOFMEMORY;
    IUnknown_AddRef(object);
    *p=(struct registered_class){.clsid=*id,.context=context,.apartment=apartment,
                                  .object=object,.refs=1};
    EnterCriticalSection(&classes_lock);
    if (find_class(id,context,apartment)) {
        LeaveCriticalSection(&classes_lock);
        release_class(p);
        return flags&REGCLS_MULTIPLEUSE ? S_OK : CO_E_OBJISREG;
    }
    if (!++next_cookie) ++next_cookie;
    p->cookie=*cookie=next_cookie;
    p->next=classes;
    classes=p;
    LeaveCriticalSection(&classes_lock);
    return S_OK;
}
HRESULT WINAPI CoRevokeClassObject(DWORD cookie)
{
    DWORD apartment;
    HRESULT hr=current_apartment(&apartment);
    if (FAILED(hr)) return hr;
    EnterCriticalSection(&classes_lock);
    struct registered_class **link=&classes;
    while (*link && (*link)->cookie!=cookie) link=&(*link)->next;
    struct registered_class *p=*link;
    if (!p) hr=E_INVALIDARG;
    else if (p->apartment!=apartment) hr=RPC_E_WRONG_THREAD;
    else *link=p->next;
    LeaveCriticalSection(&classes_lock);
    if (SUCCEEDED(hr)) release_class(p);
    return hr;
}

/* Use the existing guest registry and guest PE loader. Never pass
 * InprocServer32 to the host OS or to a native-width COM service. */
static LONG class_value(REFCLSID id,const WCHAR *name,WCHAR *value,DWORD capacity)
{
    WCHAR path[80];
    __movsw(path,L"CLSID\\{",7);
    RPC_WSTR guid;
    if (UuidToStringW((UUID *)id,&guid)) return ERROR_OUTOFMEMORY;
    for (UINT i=0;i<36;++i) path[7+i]=guid[i];
    RpcStringFreeW(&guid);
    path[43]='}';
    path[44]='\\';
    UINT i=45;
    while (*name) path[i++]=*name++;
    path[i]=0;
    HKEY key;
    LONG status=RegOpenKeyExW(HKEY_CLASSES_ROOT,path,0,KEY_QUERY_VALUE,&key);
    if (status) return status;
    DWORD type,bytes=(capacity-1)*sizeof(WCHAR);
    status=RegQueryValueExW(key,NULL,NULL,&type,(BYTE *)value,&bytes);
    RegCloseKey(key);
    if (status) return status;
    if (type!=REG_SZ || bytes%sizeof(WCHAR) || bytes>=capacity*sizeof(WCHAR)) return ERROR_INVALID_DATA;
    value[bytes/sizeof(WCHAR)]=0;
    return value[0] ? ERROR_SUCCESS : ERROR_INVALID_DATA;
}
HRESULT WINAPI CoGetTreatAsClass(REFCLSID id,CLSID *out)
{
    WCHAR text[40];
    if (!id || !out) return E_INVALIDARG;
    *out=*id;
    if (class_value(id,L"TreatAs",text,ARRAYSIZE(text))) return S_FALSE;
    if (text[0]!='{' || lstrlenW(text)!=38 || text[37]!='}') return CO_E_CLASSSTRING;
    text[37]=0;
    return UuidFromStringW(text+1,out) ? CO_E_CLASSSTRING : S_OK;
}

/* Keep one loader reference per class server for the process lifetime.
 * GetModuleHandle alone would borrow the application's reference while
 * live interfaces still use the server's vtables. */
static HRESULT server_factory(const WCHAR *name,REFCLSID id,HSTRING classid,REFIID iid,void **out)
{
    static struct class_server {
        struct class_server *next;
        HMODULE module;
    } *servers;
    HMODULE module=LoadLibraryW(name);
    if (!module) return id ? CO_E_DLLNOTFOUND : HRESULT_FROM_WIN32(GetLastError());
    struct class_server *entry=HeapAlloc(GetProcessHeap(),0,sizeof(*entry));
    if (!entry) {
        FreeLibrary(module);
        return E_OUTOFMEMORY;
    }
    typedef HRESULT (WINAPI *get_factory)(REFCLSID,REFIID,void **);
    HRESULT hr;
    if (id) {
        get_factory get=(get_factory)GetProcAddress(module,"DllGetClassObject");
        hr=get ? get(id,iid,out) : CO_E_ERRORINDLL;
    } else {
        PFNGETACTIVATIONFACTORY get=(void *)GetProcAddress(module,"DllGetActivationFactory");
        hr=get ? query_activation_factory(get,classid,iid,out) : E_FAIL;
    }
    if (SUCCEEDED(hr)) {
        EnterCriticalSection(&classes_lock);
        struct class_server *s=servers;
        while (s && s->module!=module) s=s->next;
        if (!s) {
            entry->module=module;
            entry->next=servers;
            servers=entry;
            entry=NULL;
        }
        LeaveCriticalSection(&classes_lock);
    }
    if (entry) {
        HeapFree(GetProcessHeap(),0,entry);
        FreeLibrary(module);
    }
    return hr;
}

/* Unpackaged WinRT servers use the guest's 32-bit registry view.
 * RegGetValueW expands REG_EXPAND_SZ via the guest environment and
 * includes the terminator when sizing string data. */
HRESULT WINAPI RoGetActivationFactory(HSTRING classid,REFIID iid,void **out)
{
    PFNGETACTIVATIONFACTORY callback;
    HRESULT hr=resolve_activation_callback(classid,iid,out,&callback);
    if (FAILED(hr)) return hr;
    if (callback) return query_activation_factory(callback,classid,iid,out);

    UINT32 len=0;
    const WCHAR *name=WindowsGetStringRawBuffer(classid,&len);
    if (!len) return REGDB_E_CLASSNOTREG;
    for (UINT32 i=0;i<len;i++) if (!name[i] || name[i]=='\\') return REGDB_E_CLASSNOTREG;
    UINT32 package_size=0;
    if (GetCurrentPackageFullName(&package_size,NULL)!=APPMODEL_ERROR_NO_PACKAGE)
        return REGDB_E_CLASSNOTREG;

    HKEY root;
    LSTATUS error=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"Software\\Microsoft\\WindowsRuntime\\ActivatableClassId",
                               0,KEY_READ,&root);
    if (error) return error==ERROR_FILE_NOT_FOUND ? REGDB_E_CLASSNOTREG : REGDB_E_READREGDB;
    DWORD size=0;
    WCHAR *path=NULL;
    error=RegGetValueW(root,name,L"DllPath",RRF_RT_REG_SZ,NULL,NULL,&size);
    if (!error && (size<2*sizeof(WCHAR) || size%sizeof(WCHAR) || size>65536)) error=ERROR_INVALID_DATA;
    if (!error) {
        path=HeapAlloc(GetProcessHeap(),0,size);
        if (!path) error=ERROR_OUTOFMEMORY;
        else error=RegGetValueW(root,name,L"DllPath",RRF_RT_REG_SZ,NULL,path,&size);
    }
    RegCloseKey(root);
    if (error==ERROR_FILE_NOT_FOUND) hr=REGDB_E_CLASSNOTREG;
    else if (error==ERROR_OUTOFMEMORY) hr=E_OUTOFMEMORY;
    else if (error || size<2*sizeof(WCHAR) || size%sizeof(WCHAR) || path[size/sizeof(WCHAR)-1] || !path[0])
        hr=REGDB_E_READREGDB;
    else hr=server_factory(path,NULL,classid,iid,out);
    if (path) HeapFree(GetProcessHeap(),0,path);
    return hr;
}

static HRESULT com_get_class_object(REFCLSID id,DWORD context,COSERVERINFO *server,REFIID iid,void **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    if (!id || !iid) return E_INVALIDARG;
    DWORD apartment;
    HRESULT hr=current_apartment(&apartment);
    if (FAILED(hr)) return hr;
    if (server && server->pwszName && *server->pwszName) return REGDB_E_CLASSNOTREG;
    EnterCriticalSection(&classes_lock);
    struct registered_class *p=find_class(id,context,apartment);
    if (p) InterlockedIncrement(&p->refs);
    LeaveCriticalSection(&classes_lock);
    if (p) {
        hr=IUnknown_QueryInterface(p->object,iid,out);
        release_class(p);
        return hr;
    }
    if (!(context&CLSCTX_INPROC_SERVER)) return REGDB_E_CLASSNOTREG;
    WCHAR path[MAX_PATH+2];
    if (class_value(id,L"InprocServer32",path,ARRAYSIZE(path))) return REGDB_E_CLASSNOTREG;
    WCHAR *name=path;
    if (*name=='"') {
        DWORD len=lstrlenW(name);
        if (len<3 || name[len-1]!='"') return CO_E_DLLNOTFOUND;
        name[len-1]=0;
        ++name;
    }
    return server_factory(name,id,NULL,iid,out);
}
#include "wine-ole32.inc"
#include "../dlls/classic-error-info.h"
