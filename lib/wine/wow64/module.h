/* SPDX-License-Identifier: MIT */
#include "module-requests.h"
DWORD WINAPI GuestModule(DWORD,DWORD,DWORD,DWORD);

#include "static-tls.h"
#include "dynamic-tls.h"

typedef BOOL (WINAPI *dll_entry)(HMODULE,DWORD,void *);

BOOL WINAPI PortFreeLibrary(HMODULE module);
static BOOL attach_modules(HMODULE root,void *reserved)
{
    if (!tls_register_images()) {
        if (!reserved) PortFreeLibrary(root);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    DWORD base;
    while ((base=GuestModule(WOW_MODULE_NEXT,(DWORD)root,0,0))) {
        dll_entry entry=(dll_entry)GuestModule(WOW_MODULE_ENTRY,base,0,0);
        tls_callbacks(base,DLL_PROCESS_ATTACH,reserved);
        if (entry && !entry((HMODULE)base,DLL_PROCESS_ATTACH,reserved)) {
            tls_callbacks(base,DLL_PROCESS_DETACH,reserved);
            entry((HMODULE)base,DLL_PROCESS_DETACH,reserved);
            if (!reserved) PortFreeLibrary(root);
            SetLastError(ERROR_DLL_INIT_FAILED);
            return FALSE;
        }
        GuestModule(WOW_MODULE_INITIALIZED,base,0,0);
    }
    return TRUE;
}
void WINAPI PortExecuteInitializeModules(void)
{
    init_tls_slots();
    if (!tls_thread_init() || !attach_modules(main_image(),main_image())) ExitProcess(0xc0000142);
    tls_callbacks((DWORD)main_image(),DLL_PROCESS_ATTACH,main_image());
    DWORD (WINAPI *entry)(void)=(void *)GuestModule(WOW_MODULE_ENTRY,(DWORD)main_image(),0,0);
    ExitProcess(entry());
}

HMODULE WINAPI GuestOpenDatafile(LPCWSTR,DWORD);
BOOL WINAPI GuestFreeDatafile(HMODULE);
BOOL WINAPI PortGetModuleHandleExW(DWORD,LPCWSTR,HMODULE *);
DWORD WINAPI PortGetModuleFileNameW(HMODULE,WCHAR *,DWORD);

static HMODULE get_module(const WCHAR *name,BOOL load,DWORD flags)
{
    if (!name && !load) return main_image();
    if (!name || (flags&LOAD_WITH_ALTERED_SEARCH_PATH && flags&0x1f00)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    const DWORD resource_flags=LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_AS_IMAGE_RESOURCE;
    if (load && (flags&resource_flags) &&
        !(flags&~(resource_flags|LOAD_WITH_ALTERED_SEARCH_PATH|LOAD_LIBRARY_SEARCH_SYSTEM32))) {
        /* Borrow a reference to the loaded image, but never match a
         * different directory just because the two basenames are equal. */
        HMODULE present;
        if (!(flags&LOAD_LIBRARY_SEARCH_SYSTEM32) && PortGetModuleHandleExW(0,name,&present)) {
            const WCHAR *p=name;
            while (*p && *p!=L'\\' && *p!=L'/' && *p!=L':') ++p;
            WCHAR path[MAX_PATH];
            if (!*p || (PortGetModuleFileNameW(present,path,MAX_PATH) &&
                        CompareStringOrdinal(path,-1,name,-1,TRUE)==CSTR_EQUAL)) return present;
            PortFreeLibrary(present);
        }
        /* Resource-only mappings do not participate in the PE32 loader,
         * TLS initialization or DllMain notifications. */
        return GuestOpenDatafile(name,flags);
    }
    if (flags==0x4000 /* LOAD_LIBRARY_SEARCH_SYSTEM32_NO_FORWARDER */) flags=LOAD_LIBRARY_SEARCH_SYSTEM32;
    if ((flags&LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR) && (!name[0] || name[1]!=':' ||
        (name[2]!='\\' && name[2]!='/') || !name[3] || (unsigned)((name[0]|32)-'a')>25)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (flags!=LOAD_WITH_ALTERED_SEARCH_PATH && (flags&~0x1f00)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    DWORD error=ERROR_MOD_NOT_FOUND;
    HMODULE module=(HMODULE)GuestModule(load ? WOW_MODULE_LOAD : WOW_MODULE_FIND,flags,(DWORD)name,(DWORD)&error);
    if (!module) SetLastError(error);
    else if (load && !attach_modules(module,NULL)) return NULL;
    return module;
}
static HMODULE get_module_ansi(const char *name,BOOL load,DWORD flags)
{
    WCHAR wide[MAX_PATH];
    if (name && !MultiByteToWideChar(CP_ACP,0,name,-1,wide,MAX_PATH)) return NULL;
    return get_module(name ? wide : NULL,load,flags);
}
HMODULE WINAPI PortGetModuleHandleA(LPCSTR name) { return get_module_ansi(name,FALSE,0); }
HMODULE WINAPI PortGetModuleHandleW(LPCWSTR name) { return get_module(name,FALSE,0); }
BOOL WINAPI PortGetModuleHandleExW(DWORD flags,LPCWSTR name,HMODULE *out)
{
    if (out) *out=NULL;
    const DWORD ref_flags=GET_MODULE_HANDLE_EX_FLAG_PIN|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!out || (flags&~(ref_flags|GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS)) ||
        (flags&ref_flags)==ref_flags) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *out=(HMODULE)GuestModule(WOW_MODULE_FIND_EX,flags,(DWORD)name,0);
    if (*out) return TRUE;
    SetLastError(ERROR_MOD_NOT_FOUND);
    return FALSE;
}
BOOL WINAPI PortGetModuleHandleExA(DWORD flags,LPCSTR name,HMODULE *out)
{
    WCHAR wide[MAX_PATH];
    if (!name || (flags&GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS))
        return PortGetModuleHandleExW(flags,(const WCHAR *)name,out);
    if (!MultiByteToWideChar(CP_ACP,0,name,-1,wide,MAX_PATH)) {
        if (out) *out=NULL;
        return FALSE;
    }
    return PortGetModuleHandleExW(flags,wide,out);
}
HMODULE WINAPI PortLoadLibraryExA(LPCSTR name,HANDLE reserved,DWORD flags)
{
    if (reserved) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    return get_module_ansi(name,TRUE,flags);
}
HMODULE WINAPI PortLoadLibraryExW(LPCWSTR name,HANDLE reserved,DWORD flags)
{
    if (reserved) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    return get_module(name,TRUE,flags);
}
HMODULE WINAPI PortLoadLibraryA(LPCSTR name) { return PortLoadLibraryExA(name,NULL,0); }
HMODULE WINAPI PortLoadLibraryW(LPCWSTR name) { return PortLoadLibraryExW(name,NULL,0); }
BOOL WINAPI PortFreeLibrary(HMODULE module)
{
    if ((DWORD)module&3) return GuestFreeDatafile(module);
    if (!GuestModule(WOW_MODULE_FREE,(DWORD)module,0,0)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    DWORD base;
    while ((base=GuestModule(WOW_MODULE_UNLOAD_NEXT,0,0,0))) {
        dll_entry entry=(dll_entry)GuestModule(WOW_MODULE_DETACH_ENTRY,base,0,0);
        if (GuestModule(WOW_MODULE_IS_ATTACHED,base,0,0)) tls_callbacks(base,DLL_PROCESS_DETACH,NULL);
        if (entry) entry((HMODULE)base,DLL_PROCESS_DETACH,NULL);
        tls_unregister_image(base);
        GuestModule(WOW_MODULE_RELEASE,base,0,0);
    }
    return TRUE;
}
BOOL WINAPI PortDisableThreadLibraryCalls(HMODULE module)
{
    if (GuestModule(WOW_MODULE_NO_THREAD_CALLS,(DWORD)module,0,0)) return TRUE;
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}
FARPROC WINAPI PortGetProcAddress(HMODULE module,LPCSTR name)
{
    DWORD pending=0;
    FARPROC proc=(FARPROC)GuestModule(WOW_MODULE_PROC,(DWORD)module,(DWORD)name,(DWORD)&pending);
    if (!proc) SetLastError(ERROR_PROC_NOT_FOUND);
    else if (pending && !attach_modules(module,NULL)) return NULL;
    return proc;
}
DWORD WINAPI PortGetModuleFileNameW(HMODULE module,WCHAR *out,DWORD cap)
{
    if (!cap) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    DWORD length=GuestModule(WOW_MODULE_PATH,(DWORD)module,(DWORD)out,cap);
    if (!length) SetLastError(ERROR_MOD_NOT_FOUND);
    else if (length>=cap) SetLastError(ERROR_INSUFFICIENT_BUFFER);
    return length;
}
DWORD WINAPI PortGetModuleFileNameA(HMODULE module,char *out,DWORD cap)
{
    WCHAR wide[MAX_PATH];
    char bytes[MAX_PATH*4];
    if (!cap) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    DWORD length=PortGetModuleFileNameW(module,wide,MAX_PATH);
    if (!length) return 0;
    int size=WideCharToMultiByte(CP_ACP,0,wide,length,bytes,sizeof(bytes),NULL,NULL);
    if (!size) return 0;
    DWORD i=0;
    while (i<(DWORD)size && i+1<cap) { out[i]=bytes[i]; ++i; }
    out[i]=0;
    if ((DWORD)size>=cap) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return cap; }
    return size;
}
