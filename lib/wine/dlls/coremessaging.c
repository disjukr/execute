/* Use the application's in-process dispatcher and its guest ALPC registrar.
 * A separate OS CoreMessaging instance would require the Windows service
 * registrar and would not own the thread's App SDK dispatcher. */
#include <windows.h>
#include <winternl.h>

HRESULT WINAPI CoreUICreateEx(DWORD flags,IUnknown **session)
{
    if (!session) return E_POINTER;
    *session=NULL;
    if ((flags&~7u) || (flags&6)==6) return E_INVALIDARG;
    HMODULE runtime=GetModuleHandleW(L"CoreMessagingXP.dll");
    if (!runtime) return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    HRESULT (WINAPI *create)(DWORD,IUnknown **)=(void *)GetProcAddress(runtime,"CoreMsgCreateSession");
    return create ? create(flags,session) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}

HRESULT WINAPI CoreUICreate(IUnknown **session)
{
    return CoreUICreateEx(0,session);
}

HRESULT WINAPI CoreUIOpenExisting(IUnknown **session)
{
    if (!session) return E_POINTER;
    *session=NULL;
    HMODULE runtime=GetModuleHandleW(L"CoreMessagingXP.dll");
    if (!runtime) return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    HRESULT (WINAPI *open)(IUnknown **)=(void *)GetProcAddress(runtime,"CoreMsgGetExistingSession");
    return open ? open(session) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}

/* The desktop registrar lives outside the package. Keep its named endpoints
 * in the guest object namespace and tie each registration to its dispatcher
 * thread. External debugger connections are outside this namespace. */
struct diagnostics_port {
    HANDLE listener;
    FARPROC callback;
    void *context;
};
static LONG port_slot=FLS_OUT_OF_INDEXES;

static void WINAPI release_port(void *value)
{
    struct diagnostics_port *port=value;
    if (!port) return;
    CloseHandle(port->listener);
    HeapFree(GetProcessHeap(),0,port);
}

HRESULT WINAPI VisualDiagnosticsPort_Register(const WCHAR *name,FARPROC callback,void *context)
{
    static const WCHAR prefix[]=L"\\RPC Control\\";
    WCHAR path[MAX_PATH];
    ULONG length=ARRAYSIZE(prefix)-1;
    if (!name || !*name || !callback) return E_INVALIDARG;
    for (ULONG i=0;i<length;i++) path[i]=prefix[i];
    while (*name) {
        if (*name=='\\' || length>=ARRAYSIZE(path)-1) return E_INVALIDARG;
        path[length++]=*name++;
    }
    path[length]=0;
    if (port_slot==-1) {
        DWORD slot=FlsAlloc(release_port);
        if (slot==FLS_OUT_OF_INDEXES) return E_OUTOFMEMORY;
        if (InterlockedCompareExchange(&port_slot,slot,-1)!=-1) FlsFree(slot);
    }
    if (FlsGetValue(port_slot)) return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);

    NTSTATUS (WINAPI *create)(HANDLE *,OBJECT_ATTRIBUTES *,void *)=
        (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtAlpcCreatePort");
    if (!create) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    struct diagnostics_port *port=HeapAlloc(GetProcessHeap(),0,sizeof(*port));
    if (!port) return E_OUTOFMEMORY;
    UNICODE_STRING object_name={length*sizeof(WCHAR),sizeof(path),path};
    OBJECT_ATTRIBUTES attrs={.Length=sizeof(attrs),.ObjectName=&object_name,.Attributes=OBJ_CASE_INSENSITIVE};
    NTSTATUS status=create(&port->listener,&attrs,NULL);
    if (status<0) {
        HeapFree(GetProcessHeap(),0,port);
        return HRESULT_FROM_NT(status);
    }
    port->callback=callback;
    port->context=context;
    if (!FlsSetValue(port_slot,port)) {
        release_port(port);
        return E_OUTOFMEMORY;
    }
    return S_OK;
}

HRESULT WINAPI VisualDiagnosticsPort_Unregister(void)
{
    struct diagnostics_port *port=port_slot==-1 ? NULL : FlsGetValue(port_slot);
    if (!port) return S_FALSE;
    if (!FlsSetValue(port_slot,NULL)) return HRESULT_FROM_WIN32(GetLastError());
    release_port(port);
    return S_OK;
}
