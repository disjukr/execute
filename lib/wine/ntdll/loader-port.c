/* Compiled after Wine loader.c, with all memory operands in guest VA space. */
#include "wine-command.inc"

WINE_MODREF *register_image(HMODULE base, const WCHAR *path)
{
    WCHAR name[264] = L"\\??\\";
    size_t n = wcslen(path);
    if (n >= ARRAY_SIZE(name) - 4) return NULL;
    memcpy(name + 4, path, (n + 1) * sizeof(WCHAR));
    UNICODE_STRING nt_name;
    RtlInitUnicodeString(&nt_name, name);
    return alloc_module(base, &nt_name, FALSE);
}

static const char *failed_library, *failed_symbol;
const char *missing_dll(void) { return failed_library; }
const char *missing_symbol(void) { return failed_symbol; }

static ULONG_PTR missing_import(const char *dll, const char *name)
{
    failed_library = dll;
    failed_symbol = name;
    return 0;
}

static NTSTATUS mapped_dll(const WCHAR *name, WINE_MODREF **out)
{
    extern WINE_MODREF *map_library(const WCHAR *);
    *out = find_basename_module(name);
    if (!*out) {
        if (!(*out = map_library(name))) return STATUS_DLL_NOT_FOUND;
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
    if (!status) InsertTailList( &tls_threads, &NtCurrentTeb()->TlsLinks );
    return status;
}

static NTSTATUS mapped_activation_context(LDR_DATA_TABLE_ENTRY *entry)
{
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS bind_image(WINE_MODREF *exe)
{
    RtlEnterCriticalSection(&loader_section);
    NTSTATUS status = fixup_imports(exe, NULL);
    RtlLeaveCriticalSection(&loader_section);
    return failed_library ? STATUS_PROCEDURE_NOT_FOUND : status;
}

NTSTATUS attach_dependencies(WINE_MODREF *exe)
{
    RtlEnterCriticalSection(&loader_section);
    NTSTATUS status = start_guest_tls();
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

void init_guest_thread(TEB *teb, PEB *peb, void *bottom, void *top, unsigned pid, unsigned tid)
{
    C_ASSERT(sizeof(TEB) <= 0x4000);
    teb->Peb = peb;
    teb->Tib.Self = &teb->Tib;
    teb->Tib.StackBase = top;
    teb->Tib.StackLimit = bottom;
    teb->ClientId.UniqueProcess = ULongToHandle(pid);
    teb->ClientId.UniqueThread = ULongToHandle(tid);
}

BOOL start_process(HMODULE image, void *stack_top, SIZE_T stack_size, WCHAR *path, WCHAR *command, WCHAR *directory, unsigned pid, unsigned tid, unsigned processors)
{
    TEB *teb = NtCurrentTeb();
    PEB *peb = (PEB *)(teb + 1);
    C_ASSERT(sizeof(TEB) + sizeof(PEB) < 48 * 1024);
    init_guest_thread(teb,peb,(BYTE *)stack_top - stack_size,stack_top,pid,tid);
    peb->NumberOfProcessors = processors;
    peb->ImageBaseAddress = image;
    unsigned int i;
#include "wine-peb.inc"
    if (!peb->ProcessHeap) return FALSE;
    InitializeListHead( &tls_threads );
    tls_dirs = RtlAllocateHeap( GetProcessHeap(), HEAP_ZERO_MEMORY, tls_module_count * sizeof(*tls_dirs) );
    if (!tls_dirs) return FALSE;
    UNICODE_STRING name, cmd, cwd;
    RtlInitUnicodeString(&name, path);
    RtlInitUnicodeString(&cmd, command);
    if (*directory) RtlInitUnicodeString(&cwd, directory);
    else {
        cwd = name;
        while (cwd.Length && cwd.Buffer[cwd.Length / sizeof(WCHAR)-1] != '\\') cwd.Length -= sizeof(WCHAR);
        cwd.MaximumLength = cwd.Length;
    }
    if (cwd.Length >= MAX_PATH * sizeof(WCHAR)) return FALSE;
    WCHAR env[] = L"SystemRoot=C:\\windows\0";
    if (RtlCreateProcessParametersEx(&peb->ProcessParameters, &name, NULL, &cwd, &cmd, env,
            NULL, NULL, NULL, NULL, PROCESS_PARAMS_FLAG_NORMALIZED)) return FALSE;
    extern void msvcrt_init_mt_locks(void);
    msvcrt_init_mt_locks();
    init_command_line(peb->ProcessParameters);
    return TRUE;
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
