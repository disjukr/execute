/* Compiled after Wine loader.c, with all memory operands in guest VA space. */
#include "wine-command.inc"
#include "../extended-drive.h"
#include "wine-api-set.inc"
#include "../../process/cwd-layout.h"
#include "../../process/layout.h"
C_ASSERT(FIELD_OFFSET(PEB,ProcessParameters)==GUEST_PEB_PROCESS_PARAMETERS);
C_ASSERT(FIELD_OFFSET(PEB,FastPebLock)==GUEST_PEB_FAST_LOCK);
C_ASSERT(FIELD_OFFSET(RTL_USER_PROCESS_PARAMETERS,CurrentDirectory)==GUEST_PARAMETERS_CURRENT_DIRECTORY);
C_ASSERT(FIELD_OFFSET(CURDIR,DosPath)==0 && FIELD_OFFSET(UNICODE_STRING,Buffer)==8);
C_ASSERT(GUEST_CWD_CAPACITY==MAX_PATH);

WINE_MODREF *register_image(HMODULE base, const WCHAR *path, BOOL package_image, BOOL embedded)
{
    WCHAR local[MAX_PATH+4],*name=local;
    size_t n = wcslen(path);
    /* alloc_module consumes a prefixed NT name, then copies the DOS path
     * into the loader entry. Count both the prefix and the terminator. */
    if (n+5>0xffff/sizeof(WCHAR)) return NULL;
    if (n+5>ARRAY_SIZE(local) && !(name=RtlAllocateHeap(GetProcessHeap(),0,(n+5)*sizeof(WCHAR))))
        return NULL;
    memcpy(name, L"\\??\\", 4*sizeof(WCHAR));
    memcpy(name + 4, path, (n + 1) * sizeof(WCHAR));
    UNICODE_STRING nt_name;
    RtlInitUnicodeString(&nt_name, name);
    WINE_MODREF *module = alloc_module(base, &nt_name, FALSE);
    if (name!=local) RtlFreeHeap(GetProcessHeap(),0,name);
    if (module) {
        module->package_image = package_image;
        module->embedded = embedded;
        /* Wine's build_ntdll_module and LdrInitializeThunk establish these
         * nodes before import binding. The guest mapper replaces both steps.
         * Dependency traversal excludes the two bootstrap nodes. */
        if (embedded && !wcsnicmp(module->ldr.BaseDllName.Buffer,L"ntdll.dll",10)) {
            module->ldr.Flags &= ~LDR_DONT_RESOLVE_REFS;
            node_ntdll = module->ldr.DdagNode;
        }
        if (embedded && !wcsnicmp(module->ldr.BaseDllName.Buffer,L"kernel32.dll",13))
            node_kernel32 = module->ldr.DdagNode;
    }
    return module;
}

extern ULONG_PTR system_information_gate(void);
extern ULONG_PTR csr_connect_gate(void);
extern ULONG_PTR heap_service_gate(unsigned);
extern ULONG_PTR module_query_gate(unsigned);
extern ULONG_PTR dynamic_tls_gate(unsigned);
extern ULONG_PTR dll_handle_gate(void);
extern ULONG_PTR ldr_proc_gate(unsigned);
extern ULONG_PTR ldr_load_gate(void);
extern ULONG_PTR fls_service_gate(unsigned);

/* Follow the PE export, not a build-specific Windows syscall number.
 * Bind the direct Nt export and its same-RVA aliases, including by ordinal. */
static FARPROC guest_system_export(const struct import_context *context, DWORD ordinal, FARPROC proc)
{
    WINE_MODREF *module = get_modref(context->module);
    /* The embedded PEs already export guest thunks that invoke these
     * services. Keep their actual addresses so imports and dynamic lookup
     * agree with the PE export table and address-to-module queries. */
    if (!module || module->embedded) return proc;
    const DWORD *functions = get_rva(context->module, context->exports->AddressOfFunctions);
    /* App SDK's in-process dispatcher has no Windows diagnostics registrar.
     * Keep the package's UDK for all other calls. The guest-only forwarders
     * are available when the App Runtime CoreMessaging bridge is installed. */
    static const WCHAR udk[]=L"Microsoft.Internal.FrameworkUdk.dll";
    if (module->package_image && context->importer &&
        !wcsnicmp(module->ldr.BaseDllName.Buffer,udk,ARRAY_SIZE(udk))) {
        static const char * const ports[]={
            "coremessaging.VisualDiagnosticsPort_Register",
            "coremessaging.VisualDiagnosticsPort_Unregister"
        };
        for (unsigned i=0;i<ARRAY_SIZE(ports);++i) {
            int index=find_name_in_exports(context->module,context->exports,strchr(ports[i],'.')+1);
            if (index>=0 && (DWORD)index<context->exports->NumberOfFunctions &&
                functions[index]==functions[ordinal]) {
                FARPROC target;
                if (!find_forwarded_export(context,ports[i],&target)) return target;
                break;
            }
        }
        return proc;
    }
    if (!wcsnicmp(module->ldr.BaseDllName.Buffer,L"kernelbase.dll",15) ||
        !wcsnicmp(module->ldr.BaseDllName.Buffer,L"kernel32.dll",13)) {
        static const char * const tls[]={"TlsAlloc","TlsFree","TlsGetValue","TlsSetValue"};
        for (unsigned i=0;i<ARRAY_SIZE(tls);++i) {
            int index=find_name_in_exports(context->module,context->exports,tls[i]);
            if (index>=0 && (DWORD)index<context->exports->NumberOfFunctions &&
                functions[index]==functions[ordinal]) return (FARPROC)dynamic_tls_gate(i);
        }
        static const char * const query[]={"GetModuleFileNameW","GetModuleHandleA","GetModuleHandleW","GetProcAddress","ResolveDelayLoadedAPI"};
        for (unsigned i=0;i<ARRAY_SIZE(query);++i) {
            int index=find_name_in_exports(context->module,context->exports,query[i]);
            if (index>=0 && (DWORD)index<context->exports->NumberOfFunctions &&
                functions[index]==functions[ordinal]) return (FARPROC)module_query_gate(i);
        }
        return proc;
    }
    if (wcsnicmp(module->ldr.BaseDllName.Buffer,L"ntdll.dll",10)) return proc;
    static const char * const rtl_tls[]={"RtlTlsAlloc","RtlTlsFree","RtlTlsSetValue"};
    for (unsigned i=0;i<ARRAY_SIZE(rtl_tls);++i) {
        int index=find_name_in_exports(context->module,context->exports,rtl_tls[i]);
        if (index>=0 && (DWORD)index<context->exports->NumberOfFunctions &&
            functions[index]==functions[ordinal]) return (FARPROC)dynamic_tls_gate(i+4);
    }
    int delay=find_name_in_exports(context->module,context->exports,"LdrResolveDelayLoadedAPI");
    if (delay>=0 && (DWORD)delay<context->exports->NumberOfFunctions &&
        functions[delay]==functions[ordinal]) return (FARPROC)module_query_gate(4);
    int query = find_name_in_exports(context->module, context->exports, "NtQuerySystemInformation");
    if (query >= 0 && (DWORD)query < context->exports->NumberOfFunctions &&
        functions[query] == functions[ordinal]) return (FARPROC)system_information_gate();
    int csr = find_name_in_exports(context->module, context->exports, "CsrClientConnectToServer");
    if (csr >= 0 && (DWORD)csr < context->exports->NumberOfFunctions &&
        functions[csr] == functions[ordinal]) return (FARPROC)csr_connect_gate();
    int handle = find_name_in_exports(context->module, context->exports, "LdrGetDllHandle");
    if (handle >= 0 && (DWORD)handle < context->exports->NumberOfFunctions &&
        functions[handle] == functions[ordinal]) return (FARPROC)dll_handle_gate();
    int load = find_name_in_exports(context->module, context->exports, "LdrLoadDll");
    if (load >= 0 && (DWORD)load < context->exports->NumberOfFunctions &&
        functions[load] == functions[ordinal]) return (FARPROC)ldr_load_gate();
    static const char * const fls[] = {"RtlFlsAlloc", "RtlFlsFree", "RtlFlsGetValue", "RtlFlsSetValue"};
    for (unsigned i=0;i<ARRAY_SIZE(fls);++i) {
        int entry = find_name_in_exports(context->module, context->exports, fls[i]);
        if (entry >= 0 && (DWORD)entry < context->exports->NumberOfFunctions &&
            functions[entry] == functions[ordinal]) return (FARPROC)fls_service_gate(i);
    }
    static const char * const procedures[] = {
        "LdrGetProcedureAddress", "LdrGetProcedureAddressEx", "LdrGetProcedureAddressForCaller"
    };
    for (unsigned i=0;i<ARRAY_SIZE(procedures);++i) {
        int entry = find_name_in_exports(context->module, context->exports, procedures[i]);
        if (entry >= 0 && (DWORD)entry < context->exports->NumberOfFunctions &&
            functions[entry] == functions[ordinal]) return (FARPROC)ldr_proc_gate(i != 0);
    }
    /* These operate on the Wine heap installed in the guest PEB. Windows'
     * native allocator cannot interpret that heap's bookkeeping. */
    static const char * const heap[] = {"RtlAllocateHeap","RtlFreeHeap","RtlSizeHeap","RtlReAllocateHeap"};
    for (unsigned i=0;i<ARRAY_SIZE(heap);++i) {
        int entry = find_name_in_exports(context->module, context->exports, heap[i]);
        if (entry >= 0 && (DWORD)entry < context->exports->NumberOfFunctions &&
            functions[entry] == functions[ordinal]) return (FARPROC)heap_service_gate(i);
    }
    return proc;
}

static const char *failed_library, *failed_symbol;
static const WCHAR *failed_importer, *failed_target;
const char *missing_dll(void) { return failed_library; }
const char *missing_symbol(void) { return failed_symbol; }
const WCHAR *missing_importer(void) { return failed_importer; }
const WCHAR *missing_target(void) { return failed_target; }

/* Wine's allocate_stub defers an unavailable entry point until first use.
 * Package frameworks import optional system APIs even on paths that never
 * invoke them. Give each such import a distinct address in the unmapped
 * guard page, so the emulator can report the exact import on access.
 * This also applies to framework images activated later through WinRT. */
struct deferred_import
{
    const char *dll, *symbol;
    const WCHAR *importer, *target;
};
static struct deferred_import *deferred;
static unsigned deferred_count;
static BOOL binding_package;
static BOOL binding_desktop;
extern BOOL known_system_import(const char *dll, const char *name, HMODULE target);
#define IMPORT_TRAP_BASE (EXECUTE_STARTUP_BASE + EXECUTE_WINE_DATA_GUARD)

const struct deferred_import *deferred_import_at(ULONG_PTR address)
{
    ULONG_PTR index = address - IMPORT_TRAP_BASE;
    return index < deferred_count ? &deferred[index] : NULL;
}

static ULONG_PTR missing_import(WINE_MODREF *importer, WINE_MODREF *target, const char *dll, const char *name)
{
    /* A late-loaded DLL may also import optional functions. Outside startup
     * require the actual system module to be present. known_system_import
     * accepts only bundled providers and Wine-declared callable exports.
     * LoadLibrary and GetProcAddress never receive synthetic results. */
    if (deferred_count < EXECUTE_PAGE_SIZE &&
        (binding_package || ((binding_desktop || target) &&
         known_system_import(dll, name, target ? target->ldr.DllBase : NULL))))
    {
        if (!deferred)
            deferred = RtlAllocateHeap(GetProcessHeap(), 0, EXECUTE_PAGE_SIZE * sizeof(*deferred));
        if (deferred)
        {
            deferred[deferred_count] = (struct deferred_import){dll, name,
                importer->ldr.FullDllName.Buffer, target ? target->ldr.FullDllName.Buffer : NULL};
            return IMPORT_TRAP_BASE + deferred_count++;
        }
    }
    /* Keep the first failure, even when more than one IAT entry is missing. */
    if (!failed_library)
    {
        failed_library = dll;
        failed_symbol = name;
        failed_importer = importer->ldr.FullDllName.Buffer;
        failed_target = target ? target->ldr.FullDllName.Buffer : NULL;
    }
    return 0;
}

extern WINE_MODREF *map_library(const WCHAR *, int, const WCHAR *, const WCHAR *);

/* Only used during recursive fixup while holding the loader lock. */
/* Other combinations keep the Windows LOAD_LIBRARY_SEARCH_* bits.
 * Preserve the existing absolute System32 and default-directory modes. */
enum search_policy { SEARCH_NORMAL, SEARCH_SYSTEM, SEARCH_DEFAULT_DIRS, SEARCH_ALTERED, SEARCH_STARTUP,
                     SEARCH_DLL_LOAD_DIR = 0x100 };
static enum search_policy import_search;
static const WCHAR *altered_path;

static unsigned prefix_system_dll(WCHAR *path, unsigned length)
{
    unsigned prefix = ARRAY_SIZE(system_dir)-1;
    if (!length || length+prefix >= MAX_PATH) return 0;
    for (unsigned i=0;i<length;++i)
        if (path[i]=='/' || path[i]=='\\' || path[i]==':') return 0;
    for (unsigned i=length+1;i;--i) path[prefix+i-1]=path[i-1];
    memcpy(path,system_dir,prefix*sizeof(WCHAR));
    return length+prefix;
}

static WINE_MODREF *find_absolute_module(const WCHAR *path)
{
    WCHAR wide[MAX_PATH + 8] = L"\\??\\";
    size_t length = wcslen(path);
    if (length >= MAX_PATH) return NULL;
    memcpy(wide+4,path,(length+1)*sizeof(WCHAR));
    UNICODE_STRING nt_name;
    RtlInitUnicodeString(&nt_name,wide);
    WINE_MODREF *wm = find_fullname_module(&nt_name);
    /* FullDllName retains the spelling of the first load. Both DOS forms
     * still identify the same image, including during recursive fixup. */
    if (!wm) {
        memcpy(wide+4,L"\\\\?\\",4*sizeof(WCHAR));
        memcpy(wide+8,path,(length+1)*sizeof(WCHAR));
        RtlInitUnicodeString(&nt_name,wide);
        wm = find_fullname_module(&nt_name);
    }
    /* A bundled desktop module may be registered under just its basename.
     * A System32 lookup must not load a second copy of the runtime. Only
     * match a bare registration, never a private DLL with the same leaf. */
    const size_t prefix = ARRAY_SIZE(system_dir)-1;
    if (!wm && length > prefix && !wcsnicmp(path, system_dir, prefix) &&
        !wcschr(path + prefix, '\\'))
    {
        memcpy(wide + 4, path + prefix, (length - prefix + 1) * sizeof(WCHAR));
        RtlInitUnicodeString(&nt_name, wide);
        wm = find_fullname_module(&nt_name);
    }
    return wm;
}

static NTSTATUS mapped_dll(const WCHAR *name, WINE_MODREF *importer, WINE_MODREF **out, BOOL eager)
{
    WCHAR restricted[MAX_PATH];
    if (import_search==SEARCH_SYSTEM)
    {
        unsigned length=wcslen(name);
        if (length>=ARRAY_SIZE(restricted)) return STATUS_DLL_NOT_FOUND;
        memcpy(restricted,name,(length+1)*sizeof(WCHAR));
        if (!prefix_system_dll(restricted,length)) return STATUS_DLL_NOT_FOUND;
        name=restricted;
        *out=find_absolute_module(name);
    }
    else *out=find_basename_module(name);
    if (!*out) {
        /* SEARCH_STARTUP returns NULL only for an absent system DLL whose
         * individual function imports will be checked in missing_import. */
        BOOL startup = eager && importer && binding_desktop && import_search == SEARCH_NORMAL;
        if (!(*out = map_library(name, startup ? SEARCH_STARTUP : import_search,
                                 importer ? importer->ldr.FullDllName.Buffer : NULL, altered_path)))
            return startup ? STATUS_SUCCESS : STATUS_DLL_NOT_FOUND;
    } else if ((*out)->ldr.LoadCount != -1) ++(*out)->ldr.LoadCount;
    return fixup_imports(*out, NULL);
}

static NTSTATUS mapped_tls_slot(LDR_DATA_TABLE_ENTRY *entry)
{
    const IMAGE_TLS_DIRECTORY *dir;
    ULONG size;
    dir = RtlImageDirectoryEntryToData( entry->DllBase, TRUE, IMAGE_DIRECTORY_ENTRY_TLS, &size );
    if (!dir || (dir->StartAddressOfRawData == dir->EndAddressOfRawData &&
                 !dir->SizeOfZeroFill && !dir->AddressOfCallBacks)) return STATUS_SUCCESS;
    if (!alloc_tls_slot( entry )) return STATUS_NO_MEMORY;
    entry->TlsIndex = -1;
    return STATUS_SUCCESS;
}

static NTSTATUS start_guest_tls(void)
{
    NTSTATUS status = alloc_thread_tls();
    if (!status) {
        RtlAcquireSRWLockExclusive(&dynamic_tls_lock);
        InsertTailList( &tls_threads, &NtCurrentTeb()->TlsLinks );
        RtlReleaseSRWLockExclusive(&dynamic_tls_lock);
    }
    return status;
}


/* The Wine delay resolver and the linked CRT /DELAYLOAD helper share
 * Execute's dynamic load path. Keep Wine's module registration, export
 * resolution, dependency-graph walk and attach ordering. */
enum mapped_module_mode { MAPPED_LOAD, MAPPED_FIND_INTERNAL, MAPPED_FIND_PUBLIC };

static NTSTATUS mapped_load_wide(const WCHAR *name, WINE_MODREF *importer, HMODULE *handle,
                                 enum mapped_module_mode mode, enum search_policy search)
{
    WCHAR wide[MAX_PATH + 4] = L"\\\\?\\";
    WCHAR *normalized = wide + 4;
    BOOL extended = extended_drive_path(name);
    if (extended) name += 4;
    size_t n = 0;
    BOOL has_extension = FALSE, explicit = FALSE;
    while (n + 1 < MAX_PATH && name[n])
    {
        WCHAR c = name[n];
        if (c == '/' || c == '\\' || c == ':')
        {
            has_extension = FALSE;
            explicit = TRUE;
        }
        else if (c == '.') has_extension = TRUE;
        normalized[n++] = c == '/' ? '\\' : c;
    }
    if (!n || name[n]) return STATUS_DLL_NOT_FOUND;
    if (normalized[n - 1] == '.') --n;
    else if (!has_extension)
    {
        if (n + 4 >= MAX_PATH) return STATUS_DLL_NOT_FOUND;
        memcpy(normalized + n, L".dll", 4 * sizeof(WCHAR));
        n += 4;
    }
    if (!n) return STATUS_DLL_NOT_FOUND;
    normalized[n] = 0;
    /* The Windows DLL loader performs a full-path lookup even for extended
     * names. Keep its search directory independent of the display prefix. */
    if (extended) {
        collapse_path(normalized,3);
        n = wcslen(normalized);
        if (n <= 3 || normalized[n-1] == '\\') return STATUS_DLL_NOT_FOUND;
    }

    if (!explicit)
    {
        const API_SET_NAMESPACE *map = NtCurrentTeb()->Peb->ApiSetMap;
        const API_SET_NAMESPACE_ENTRY *entry;
        UNICODE_STRING target;
        if (!get_apiset_entry( map, normalized, n, &entry ))
        {
            NTSTATUS status = get_apiset_target( map, entry,
                importer ? importer->ldr.BaseDllName.Buffer : NULL, &target );
            /* Desktop schema entries may have no platform host. Keep an
             * explicit host mapping intact when the supplied schema has one. */
            if (status == STATUS_DLL_NOT_FOUND)
            {
                static const UNICODE_STRING scope = RTL_CONSTANT_STRING(L"ext-ms-win-rtcore-minuser-private-ext-l1-1-0.dll");
                UNICODE_STRING requested;
                RtlInitUnicodeString(&requested,normalized);
                if (RtlEqualUnicodeString(&requested,&scope,TRUE)) {
                    RtlInitUnicodeString(&target,L"user32.dll");
                    status=STATUS_SUCCESS;
                }
            }
            if (status) return status;
            if (target.Length >= MAX_PATH * sizeof(WCHAR)) return STATUS_DLL_NOT_FOUND;
            n = target.Length / sizeof(WCHAR);
            memcpy( normalized, target.Buffer, target.Length );
            normalized[n] = 0;
        }
    }

    if ((search==SEARCH_ALTERED || (search&SEARCH_DLL_LOAD_DIR)) && (n<3 || normalized[1]!=':' || normalized[2]!='\\'))
        return STATUS_NOT_SUPPORTED;
    if (search==SEARCH_SYSTEM)
    {
        /* LOAD_LIBRARY_SEARCH_SYSTEM32 controls the directory search, including
         * imports of an explicitly named DLL. A fully qualified root module
         * requires no search and must retain its own absolute path. */
        if (explicit) {
            if (n<3 || (unsigned)((normalized[0]|32)-'a')>25 ||
                normalized[1]!=':' || normalized[2]!='\\') return STATUS_NOT_SUPPORTED;
        } else if (!(n=prefix_system_dll(normalized,n))) return STATUS_DLL_NOT_FOUND;
        explicit = TRUE;
    }

    RtlEnterCriticalSection(&loader_section);
    WINE_MODREF *wm = NULL;
    if (!explicit) wm = find_basename_module(normalized);
    else if (n >= 3 && normalized[1] == ':' && normalized[2] == '\\')
        wm = find_absolute_module(normalized);
    if (mode != MAPPED_LOAD)
    {
        /* A completed failed attach is not visible through GetModuleHandle.
         * Do not reject an in-progress attach: same-thread DllMain may query
         * its module under this recursive loader lock. */
        if (mode == MAPPED_FIND_PUBLIC && wm &&
            wm->ldr.DdagNode->State == LdrModulesInitError) wm = NULL;
        if (wm) *handle = wm->ldr.DllBase;
        RtlLeaveCriticalSection(&loader_section);
        return wm ? STATUS_SUCCESS : STATUS_DLL_NOT_FOUND;
    }
    NTSTATUS status = STATUS_SUCCESS;
    if (wm) {
        if (wm->ldr.LoadCount != -1) ++wm->ldr.LoadCount;
    } else if (!(wm = map_library(extended ? wide : normalized, search>=SEARCH_DLL_LOAD_DIR ? search : search==SEARCH_DEFAULT_DIRS ? 2 : 1,
                                  importer ? importer->ldr.FullDllName.Buffer : NULL, NULL))) {
        status = STATUS_DLL_NOT_FOUND;
    }
    if (!status && wm->ldr.DdagNode->State == LdrModulesSnapError)
        status = STATUS_PROCEDURE_NOT_FOUND;
    if (!status && wm->ldr.DdagNode->State == LdrModulesInitError)
        status = STATUS_DLL_INIT_FAILED;
    if (!status) {
        /* The bootstrap import hook diagnoses missing exports after fixup.
         * Don't let a failed late module become callable through a partial IAT. */
        const char *prior_library = failed_library, *prior_symbol = failed_symbol;
        const WCHAR *prior_importer = failed_importer, *prior_target = failed_target;
        failed_library = failed_symbol = NULL;
        failed_importer = failed_target = NULL;
        enum search_policy previous_search=import_search;
        const WCHAR *previous_path=altered_path;
        BOOL previous_binding=binding_package;
        binding_package=wm->package_image;
        /* Keep the original DLL directory throughout recursive import fixups.
         * Restore the caller's scope before invoking any attach callbacks. */
        if (search!=SEARCH_NORMAL) {
            import_search=search;
            altered_path=search==SEARCH_ALTERED || (search&SEARCH_DLL_LOAD_DIR) ? normalized : NULL;
        }
        status = fixup_imports(wm, NULL);
        binding_package=previous_binding;
        import_search=previous_search;
        altered_path=previous_path;
        if (!status && failed_library) status = STATUS_PROCEDURE_NOT_FOUND;
        failed_library = prior_library;
        failed_symbol = prior_symbol;
        failed_importer = prior_importer;
        failed_target = prior_target;
        if (status) wm->ldr.DdagNode->State = LdrModulesSnapError;
    }
    if (!status) {
        status = process_attach(wm->ldr.DdagNode, NULL);
        if (status) wm->ldr.DdagNode->State = LdrModulesInitError;
    }
    if (!status) *handle = wm->ldr.DllBase;
    RtlLeaveCriticalSection(&loader_section);
    return status;
}

static NTSTATUS mapped_load_ascii(const char *name, WINE_MODREF *importer, HMODULE *handle)
{
    WCHAR wide[MAX_PATH];
    size_t n = 0;
    while (n + 1 < ARRAY_SIZE(wide) && name[n])
    {
        wide[n] = (unsigned char)name[n];
        ++n;
    }
    if (!n || name[n]) return STATUS_DLL_NOT_FOUND;
    wide[n] = 0;
    return mapped_load_wide(wide, importer, handle, MAPPED_LOAD, FALSE);
}

HMODULE mapped_load_library_w(const WCHAR *name)
{
    HMODULE handle = NULL;
    NTSTATUS status = name ? mapped_load_wide(name, NULL, &handle, MAPPED_LOAD, FALSE) : STATUS_INVALID_PARAMETER;
    if (status) RtlSetLastWin32Error(RtlNtStatusToDosErrorNoTeb(status));
    return handle;
}

HMODULE mapped_load_library_a(const char *name)
{
    HMODULE handle = NULL;
    NTSTATUS status = name ? mapped_load_ascii(name, NULL, &handle) : STATUS_INVALID_PARAMETER;
    if (status) RtlSetLastWin32Error(RtlNtStatusToDosErrorNoTeb(status));
    return handle;
}

NTSTATUS mapped_load_counted(const WCHAR *name, unsigned count, HMODULE *output, enum search_policy search)
{
    WCHAR wide[MAX_PATH];
    if (!count || count>=ARRAY_SIZE(wide)) return STATUS_INVALID_PARAMETER;
    for (unsigned i=0;i<count;++i)
        if (!(wide[i] = name[i])) return STATUS_INVALID_PARAMETER;
    wide[count] = 0;
    HMODULE handle = NULL;
    NTSTATUS status = mapped_load_wide(wide,NULL,&handle,MAPPED_LOAD,search);
    if (!status) *output = handle;
    return status;
}

HMODULE mapped_find_module(const WCHAR *name, unsigned count)
{
    WCHAR wide[MAX_PATH];
    if (!count || count >= ARRAY_SIZE(wide)) return NULL;
    for (unsigned i=0;i<count;++i)
    {
        if (!(wide[i] = name[i])) return NULL;
    }
    wide[count] = 0;
    HMODULE handle = NULL;
    return mapped_load_wide(wide, NULL, &handle, MAPPED_FIND_INTERNAL, FALSE) ? NULL : handle;
}

NTSTATUS mapped_find_procedure(HMODULE module, const char *name, unsigned count, ULONG ordinal, PVOID *address)
{
    PVOID proc = NULL;
    if (!count)
    {
        NTSTATUS status = LdrGetProcedureAddress(module, NULL, ordinal, &proc);
        if (!status) *address = proc;
        return status;
    }
    if (count >= 0xffffu) return STATUS_INVALID_PARAMETER;
    char *text = RtlAllocateHeap(GetProcessHeap(),0,count+1);
    if (!text) return STATUS_NO_MEMORY;
    for (unsigned i=0;i<count;++i)
    {
        if (!(text[i] = name[i]))
        {
            RtlFreeHeap(GetProcessHeap(),0,text);
            return STATUS_INVALID_PARAMETER;
        }
    }
    text[count] = 0;
    ANSI_STRING symbol = {count,count+1,text};
    NTSTATUS status = LdrGetProcedureAddress(module, &symbol, 0, &proc);
    RtlFreeHeap(GetProcessHeap(),0,text);
    if (!status) *address = proc;
    return status;
}

FARPROC mapped_get_proc_address(HMODULE handle, const char *name)
{
    ANSI_STRING symbol;
    BOOL by_name = (ULONG_PTR)name > 0xffff;
    if (by_name) RtlInitAnsiString(&symbol, name);
    void *proc = NULL;
    NTSTATUS status = LdrGetProcedureAddress(handle, by_name ? &symbol : NULL,
                                            by_name ? 0 : (ULONG_PTR)name, &proc);
    if (status) RtlSetLastWin32Error(RtlNtStatusToDosErrorNoTeb(status));
    return proc;
}

/* Dynamic TLS access must not enter the loader lock. Application code
 * holding a lock that a DLL thread-attach callback takes may call TlsGetValue.
 * Only TlsFree needs to touch slots in other threads. */
static RTL_BITMAP guest_tls_bitmap,guest_tls_expansion_bitmap;

static RTL_BITMAP *dynamic_tls_bitmap(PEB *peb,unsigned *index)
{
    if (*index<TLS_MINIMUM_AVAILABLE) return peb->TlsBitmap;
    *index-=TLS_MINIMUM_AVAILABLE;
    return peb->TlsExpansionBitmap;
}

static void **dynamic_tls_slot(TEB *teb,unsigned index,BOOL allocate)
{
    if (index<TLS_MINIMUM_AVAILABLE) return &teb->TlsSlots[index];
    index-=TLS_MINIMUM_AVAILABLE;
    if (!teb->TlsExpansionSlots && allocate)
        teb->TlsExpansionSlots=RtlAllocateHeap(GetProcessHeap(),HEAP_ZERO_MEMORY,
                                         teb->Peb->TlsExpansionBitmap->SizeOfBitMap*sizeof(void *));
    return teb->TlsExpansionSlots ? &teb->TlsExpansionSlots[index] : NULL;
}

static BOOL dynamic_tls_allocated(PEB *peb,unsigned index)
{
    RTL_BITMAP *map=dynamic_tls_bitmap(peb,&index);
    return index<map->SizeOfBitMap && (map->Buffer[index/32] & (1u<<(index%32)));
}

ULONG mapped_tls_alloc(void)
{
    TEB *teb=NtCurrentTeb();
    unsigned index=1,limit=TLS_MINIMUM_AVAILABLE+teb->Peb->TlsExpansionBitmap->SizeOfBitMap;
    RtlAcquireSRWLockExclusive(&dynamic_tls_lock);
    for (;index<limit && dynamic_tls_allocated(teb->Peb,index);++index) {}
    if (index<limit) {
        void **slot=dynamic_tls_slot(teb,index,TRUE);
        if (slot) {
            unsigned bit=index;
            RTL_BITMAP *map=dynamic_tls_bitmap(teb->Peb,&bit);
            map->Buffer[bit/32]|=1u<<(bit%32);
            *slot=NULL;
        } else index=limit;
    }
    RtlReleaseSRWLockExclusive(&dynamic_tls_lock);
    if (index==limit) {RtlSetLastWin32Error(ERROR_NOT_ENOUGH_MEMORY);return ~0u;}
    return index;
}

NTSTATUS mapped_tls_free(unsigned index)
{
    TEB *teb=NtCurrentTeb();
    NTSTATUS status=STATUS_INVALID_PARAMETER;
    RtlAcquireSRWLockExclusive(&dynamic_tls_lock);
    if (index && dynamic_tls_allocated(teb->Peb,index)) {
        unsigned bit=index;
        RTL_BITMAP *map=dynamic_tls_bitmap(teb->Peb,&bit);
        map->Buffer[bit/32]&=~(1u<<(bit%32));
        for (LIST_ENTRY *e=tls_threads.Flink;e!=&tls_threads;e=e->Flink) {
            void **slot=dynamic_tls_slot(CONTAINING_RECORD(e,TEB,TlsLinks),index,FALSE);
            if (slot) *slot=NULL;
        }
        status=STATUS_SUCCESS;
    }
    RtlReleaseSRWLockExclusive(&dynamic_tls_lock);
    if (status) RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
    return status;
}

void *mapped_tls_get(unsigned index)
{
    TEB *teb=NtCurrentTeb();
    void *value=NULL;
    RtlAcquireSRWLockShared(&dynamic_tls_lock);
    BOOL valid=index && dynamic_tls_allocated(teb->Peb,index);
    if (valid) {
        void **slot=dynamic_tls_slot(teb,index,FALSE);
        if (slot) value=*slot;
    }
    RtlReleaseSRWLockShared(&dynamic_tls_lock);
    RtlSetLastWin32Error(valid ? ERROR_SUCCESS : ERROR_INVALID_PARAMETER);
    return value;
}

NTSTATUS mapped_tls_set(unsigned index,void *value)
{
    TEB *teb=NtCurrentTeb();
    NTSTATUS status=STATUS_INVALID_PARAMETER;
    RtlAcquireSRWLockShared(&dynamic_tls_lock);
    if (index && dynamic_tls_allocated(teb->Peb,index)) {
        void **slot=dynamic_tls_slot(teb,index,TRUE);
        if (slot) {*slot=value;status=STATUS_SUCCESS;}
        else status=STATUS_NO_MEMORY;
    }
    RtlReleaseSRWLockShared(&dynamic_tls_lock);
    if (status) RtlSetLastWin32Error(RtlNtStatusToDosErrorNoTeb(status));
    return status;
}
/* These lookups must agree with the PE loader's module registry. Do not
 * load or pin modules, and do not read native ntdll's loader globals. */
HMODULE mapped_module_handle_w(const WCHAR *name)
{
    if (!name) return NtCurrentTeb()->Peb->ImageBaseAddress;
    HMODULE handle=NULL;
    NTSTATUS status=mapped_load_wide(name,NULL,&handle,MAPPED_FIND_PUBLIC,FALSE);
    if (status) RtlSetLastWin32Error(RtlNtStatusToDosErrorNoTeb(status));
    return handle;
}

HMODULE mapped_module_handle_a(const char *name)
{
    if (!name) return mapped_module_handle_w(NULL);
    UNICODE_STRING wide;
    if (!RtlCreateUnicodeStringFromAsciiz(&wide,name)) {
        RtlSetLastWin32Error(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    HMODULE handle=mapped_module_handle_w(wide.Buffer);
    RtlFreeUnicodeString(&wide);
    return handle;
}
/* Return the exact guest module name registered by the PE loader. The
 * caller validates the guest output span before calling into Wine. */
DWORD mapped_module_filename(HMODULE module,WCHAR *buffer,DWORD chars)
{
    if (!chars) { RtlSetLastWin32Error(ERROR_INSUFFICIENT_BUFFER); return 0; }
    UNICODE_STRING name={0,chars*sizeof(WCHAR),buffer};
    NTSTATUS status=LdrGetDllFullName(module,&name);
    RtlSetLastWin32Error(RtlNtStatusToDosErrorNoTeb(status));
    if (status==STATUS_BUFFER_TOO_SMALL) {
        buffer[chars-1]=0;
        return chars;
    }
    return status==STATUS_SUCCESS ? name.Length/sizeof(WCHAR) : 0;
}
/* Query a registered PE image using the guest loader's own address index.
 * A loaded guest image has no host-derived code signing assertion. */
NTSTATUS mapped_query_image(const void *address, MEMORY_IMAGE_INFORMATION *output)
{
    LDR_DATA_TABLE_ENTRY *mod;
    C_ASSERT(sizeof(MEMORY_IMAGE_INFORMATION) == 24);
    RtlEnterCriticalSection(&loader_section);
    NTSTATUS status = LdrFindEntryForAddress(address, &mod);
    if (!status)
    {
        memset(output, 0, sizeof(*output));
        output->ImageBase = mod->DllBase;
        output->SizeOfImage = mod->SizeOfImage;
    }
    RtlLeaveCriticalSection(&loader_section);
    return status ? STATUS_INVALID_ADDRESS : STATUS_SUCCESS;
}

NTSTATUS bind_image(WINE_MODREF *exe, BOOL packaged)
{
    RtlEnterCriticalSection(&loader_section);
    actctx_init();
    binding_package = packaged;
    binding_desktop = !packaged;
    NTSTATUS status = fixup_imports(exe, NULL);
    binding_desktop = FALSE;
    binding_package = FALSE;
    RtlLeaveCriticalSection(&loader_section);
    return failed_library ? STATUS_PROCEDURE_NOT_FOUND : status;
}

NTSTATUS attach_dependencies(WINE_MODREF *exe)
{
    RtlEnterCriticalSection(&loader_section);
    NTSTATUS status = start_guest_tls();
    if (!status && node_ntdll) status = process_attach(node_ntdll, NtCurrentTeb()->Peb);
    if (!status && node_kernel32) {
        /* The embedded kernel32 imports KernelBase through forwarders.
         * Attach an already mapped system provider before its facade. */
        WINE_MODREF *base = find_absolute_module(L"C:\\Windows\\System32\\kernelbase.dll");
        if (base) status = process_attach(base->ldr.DdagNode, NtCurrentTeb()->Peb);
        if (!status) status = process_attach(node_kernel32, NtCurrentTeb()->Peb);
    }
    if (!status)
        status = walk_node_dependencies(exe->ldr.DdagNode, NtCurrentTeb()->Peb, process_attach);
    if (!status && exe->ldr.TlsIndex == -1)
        call_tls_callbacks( exe->ldr.DllBase, DLL_PROCESS_ATTACH );
    RtlLeaveCriticalSection(&loader_section);
    return status;
}

NTSTATUS relocate_image(HMODULE base)
{
    IMAGE_NT_HEADERS *nt = RtlImageNtHeader(base);
    if (!nt) return STATUS_INVALID_IMAGE_FORMAT;
    return perform_relocations(base, nt, nt->OptionalHeader.SizeOfImage);
}

void init_guest_thread(TEB *teb, PEB *peb, void *bottom, void *limit, void *top, unsigned pid, unsigned tid)
{
    C_ASSERT(sizeof(TEB) <= 0x4000);
    teb->Peb = peb;
    teb->Tib.Self = &teb->Tib;
    teb->Tib.StackBase = top;
    teb->Tib.StackLimit = limit;
    teb->DeallocationStack = bottom;
    /* Wine's init_teb initializes the scratch string used by ANSI wrappers. */
    teb->StaticUnicodeString.Buffer = teb->StaticUnicodeBuffer;
    teb->StaticUnicodeString.MaximumLength = sizeof(teb->StaticUnicodeBuffer);
    // Same empty per-thread stack shape as Wine's native TEB initialization.
    teb->ActivationContextStackPointer = &teb->ActivationContextStack;
    InitializeListHead(&teb->ActivationContextStack.FrameListCache);
    teb->ClientId.UniqueProcess = ULongToHandle(pid);
    teb->ClientId.UniqueThread = ULongToHandle(tid);
    teb->RealClientId = teb->ClientId;
}

BOOL start_process(HMODULE image, void *stack_top, void *stack_bottom, void *stack_limit, WCHAR *path, WCHAR *command, WCHAR *directory, unsigned pid, unsigned tid, unsigned processors, void *api_set_schema, const HANDLE *startup)
{
    TEB *teb = NtCurrentTeb();
    PEB *peb = (PEB *)(teb + 1);
    C_ASSERT(sizeof(TEB) + sizeof(PEB) < 48 * 1024);
    init_guest_thread(teb,peb,stack_bottom,stack_limit,stack_top,pid,tid);
    peb->NumberOfProcessors = processors;
    peb->ImageBaseAddress = image;
    unsigned int i;
#include "wine-peb.inc"
    peb->ApiSetMap = api_set_schema ? api_set_schema : (void *)guest_api_set_schema;
    if (!peb->ProcessHeap) return FALSE;
    RtlInitializeBitMap(&guest_tls_bitmap,peb->TlsBitmapBits,sizeof(peb->TlsBitmapBits)*8);
    RtlInitializeBitMap(&guest_tls_expansion_bitmap,peb->TlsExpansionBitmapBits,sizeof(peb->TlsExpansionBitmapBits)*8);
    peb->TlsBitmap=&guest_tls_bitmap;
    peb->TlsExpansionBitmap=&guest_tls_expansion_bitmap;
    peb->TlsBitmapBits[0]|=1;
    InitializeListHead( &tls_threads );
    HANDLE heap=GetProcessHeap();
    void *new_tls_dirs=RtlAllocateHeap(heap,HEAP_ZERO_MEMORY,tls_module_count*sizeof(*tls_dirs));
    if (!new_tls_dirs) return FALSE;
    RTL_USER_PROCESS_PARAMETERS *params=NULL;
    WCHAR *owned_env=NULL;
    UNICODE_STRING name, cmd, cwd;
    RtlInitUnicodeString(&name, path);
    RtlInitUnicodeString(&cmd, command);
    if (*directory) RtlInitUnicodeString(&cwd, directory);
    else {
        cwd = name;
        while (cwd.Length && cwd.Buffer[cwd.Length / sizeof(WCHAR)-1] != '\\') cwd.Length -= sizeof(WCHAR);
        cwd.MaximumLength = cwd.Length;
    }
    if (cwd.Length >= MAX_PATH * sizeof(WCHAR)) goto fail;
    /* System paths are available even without a connected user profile.
     * A child with an explicit environment keeps its caller's block. */
    WCHAR env[] = L"SystemDrive=C:\0SystemRoot=C:\\windows\0windir=C:\\windows\0";
    if (RtlCreateProcessParametersEx(&params, &name, NULL, &cwd, &cmd, startup ? (WCHAR *)(startup+4) : env,
            NULL, NULL, NULL, NULL, PROCESS_PARAMS_FLAG_NORMALIZED)) goto fail;

    if (startup) {
        params->hStdInput=startup[0];
        params->hStdOutput=startup[1];
        params->hStdError=startup[2];
        params->ConsoleHandle=startup[3];
    }
    /* Wine's process-parameters constructor stores its seed in the tail
     * of params. Like Wine's normal startup, give the environment its own
     * heap block: later RTL operations can replace/free only that block.
     * The old inline bytes still belong to params, not to the environment. */
    const SIZE_T env_size=params->EnvironmentSize;
    if (!params->Environment || env_size<sizeof(WCHAR)) goto fail;
    owned_env=RtlAllocateHeap(heap,0,env_size);
    if (!owned_env) goto fail;
    const SIZE_T capacity=RtlSizeHeap(heap,0,owned_env);
    if (capacity==(SIZE_T)-1 || capacity<env_size) goto fail;
    memcpy(owned_env,params->Environment,env_size);
    params->Environment=owned_env;
    params->EnvironmentSize=capacity;

    /* The initial guest is the only owner until startup succeeds. Do not
     * publish partial parameters or TLS directory storage on failure. */
    tls_dirs=new_tls_dirs;
    peb->ProcessParameters=params;
    extern void msvcrt_init_mt_locks(void);
    msvcrt_init_mt_locks();
    init_command_line(params);
    return TRUE;

fail:
    if (owned_env) RtlFreeHeap(heap,0,owned_env);
    if (params) RtlDestroyProcessParameters(params);
    RtlFreeHeap(heap,0,new_tls_dirs);
    return FALSE;
}
HANDLE process_heap_handle(void) { return GetProcessHeap(); }

NTSTATUS attach_guest_thread(void)
{
    RtlEnterCriticalSection(&loader_section);
    WINE_MODREF *exe = get_modref( NtCurrentTeb()->Peb->ImageBaseAddress );
    NTSTATUS status = start_guest_tls();
    if (!status)
    {
        thread_attach();
        if (exe && exe->ldr.TlsIndex == -1)
            call_tls_callbacks( exe->ldr.DllBase, DLL_THREAD_ATTACH );
    }
    RtlLeaveCriticalSection(&loader_section);
    return status;
}
