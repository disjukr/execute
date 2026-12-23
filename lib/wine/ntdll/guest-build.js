import { defaultVersionProfile } from "./version-build.js";
import { countedEnvironment } from "./environment-build.js";
import { adaptRunOnce } from "./run-once.js";
import { appendFileSync, readFileSync, writeFileSync } from "node:fs";
import { join, basename, dirname, parse } from "node:path";
import { readText, runCommand, outputOf, indexOf } from "../../build-tools.js";
import { apiSetHeader } from "./api-set-build.js";
import { guardStackOperands, boundedUnwindHelpers, boundedUnwindEntry } from "./unwind-bounds-build.js";
// Link Wine with guest-addressed globals, stack and checked memory operations.

const here = import.meta.dirname;
const layout = readText(join(here, "../../process/layout.h"));
const wineDataSize = Number(/^#define EXECUTE_WINE_DATA_SIZE (\d+)$/m.exec(layout)?.[1]);
if (!wineDataSize) throw Error("Missing guest Wine data reservation");
export const rtlGuestExports = Array.from(
  readText(join(here, "rtl-gates.inc")).matchAll(
    /^RTL_GATE_(?:VOID|RETURN)\((?:\w+, )?(\w+),/gm,
  ),
  ([, name]) => name,
);
const exports = [
  ...rtlGuestExports,
  "RtlSetHeapInformation",
  "execute_walk_unwind",
  "execute_seh_unwind_static_v1",
  "execute_seh_search_static_v1",
  "execute_seh_filter_owned_v1",
  "RtlExitUserThread",
  "RtlEnterCriticalSection",
  "RtlLeaveCriticalSection",
  "RtlInitializeCriticalSectionEx",
  "CreateThread",
  "CreateRemoteThreadEx",
  "GetExitCodeThread",
  "init_guest_thread",
  "attach_guest_thread",
  "LdrShutdownThread",
  "RtlFlsAlloc",
  "RtlFlsFree",
  "RtlFlsGetValue",
  "RtlFlsSetValue",
  "RtlProcessFlsData",
  "RtlSetLastWin32Error",
  "kernelbase_GetCurrentProcessId",
  "kernelbase_GetCurrentThreadId",
  "CreateProcessW",
  "CreateProcessAsUserW",
  "ResumeThread",
  "SuspendThread",
  "GetExitCodeProcess",
  "WaitForSingleObject",
  "WaitForSingleObjectEx",
  "CloseHandle",
  "RtlGetLastWin32Error",
  "RtlCreateHeap",
  "ExecuteDestroyGuestHeap",
  "RtlAllocateHeap",
  "RtlReAllocateHeap",
  "RtlFreeHeap",
  "RtlSizeHeap",
  "RtlValidateHeap",
  "strchr",
  "_cputs",
  "register_image",
  "start_process",
  "process_heap_handle",
  "GetCommandLineW",
  "GetEnvironmentVariableW",
  "SetEnvironmentVariableW",
  "SetEnvironmentStringsW",
  "ExpandEnvironmentStringsW",
  "GetEnvironmentStringsW",
  "FreeEnvironmentStringsW",
  "RtlGetCurrentPeb",
  "bind_image",
  "deferred_import_at",
  "missing_dll",
  "missing_symbol",
  "missing_importer",
  "missing_target",
  "RtlExitUserProcess",
  "TerminateProcess",
  "attach_dependencies",
  "LdrResolveDelayLoadedAPI",
  "mapped_load_library_a",
  "mapped_load_library_w",
  "mapped_get_proc_address",
  "mapped_find_module",
  "mapped_module_filename",
  "mapped_module_handle_a",
  "mapped_module_handle_w",
  "mapped_tls_alloc",
  "mapped_tls_free",
  "mapped_tls_get",
  "mapped_tls_set",
  "mapped_query_image",
  "mapped_load_counted",
  "mapped_find_procedure",
  "RtlImageNtHeader",
  "RtlImageDirectoryEntryToData",
  "RtlImageRvaToSection",
  "RtlImageRvaToVa",
  "RtlFindExportedRoutineByName",
  "relocate_image",
  "RtlNtStatusToDosErrorNoTeb",
  "RtlNtStatusToDosError",
  "RtlGetLastNtStatus",
  "RtlSetLastWin32ErrorAndNtStatusFromNtStatus",
  "RtlMultiByteToUnicodeN",
  "RtlMultiByteToUnicodeSize",
  "RtlUnicodeToMultiByteN",
  "RtlUnicodeToMultiByteSize",
  "RtlInitAnsiString",
  "RtlInitAnsiStringEx",
  "RtlInitUnicodeString",
  "RtlInitUnicodeStringEx",
  "RtlFreeAnsiString",
  "RtlFreeUnicodeString",
  "RtlAnsiStringToUnicodeString",
  "RtlUnicodeStringToAnsiString",
  "RtlCreateUnicodeString",
  "RtlCreateUnicodeStringFromAsciiz",
  "RtlFindActivationContextSectionString",
  "RtlFindActivationContextSectionGuid",
  "RtlQueryInformationActivationContext",
  "RtlQueryInformationActiveActivationContext",
  "RtlQueryActivationContextApplicationSettings",
  "RtlCreateActivationContext",
  "RtlGetActiveActivationContext",
  "RtlActivateActivationContext",
  "RtlDeactivateActivationContext",
  "RtlReleaseActivationContext",
  "guest_vsnprintf",
  "guest_vsnwprintf",
];
export function compileGuest(flags, dll, work) {
  const objs = [];
  let loader = readText(join(dll, "loader.c"));
  const nativeCall = "return proc( module, reason, reserved );";
  if (loader.split(nativeCall).length - 1 !== 1) {
    throw new Error("Unexpected Wine DLL entry bridge");
  }
  const unit = join(work, "guest-loader.c");
  // File search is supplied by the image mapper. Keep Wine's import binding,
  // forwarders, reference counts and DDAG traversal on the guest side.
  const hooks = {
    // Both build_import_name and explicit loads pass through this resolver.
    // Use Wine's hashed contract name so host schema revisions still match.
    "    ret->Length = value->ValueLength;": `    ret->Length = value->ValueLength;
    static const WCHAR shell_namespace[]=L"api-ms-win-shell-namespace-l1-1";
    static const WCHAR storage[]=L"windows.storage.dll";
    if (entry->HashedLength==sizeof(shell_namespace)-sizeof(WCHAR) &&
        ret->Length==sizeof(storage)-sizeof(WCHAR) &&
        !wcsnicmp((const WCHAR *)((const char *)map+entry->NameOffset),shell_namespace,
                  entry->HashedLength/sizeof(WCHAR)) &&
        !wcsnicmp(ret->Buffer,storage,ret->Length/sizeof(WCHAR)))
        RtlInitUnicodeString(ret,L"shell32.dll");`,
    "} WINE_MODREF;": "    BOOL package_image, embedded;\n} WINE_MODREF;",
    // Repeated dynamic lookups can reuse Wine's import hint check. Only
    // the sorted name index survives. Under loader_section, Wine checks
    // the current module's bounds and name, then re-reads the ordinal and
    // resolves forwarders normally, including after unload and VA reuse.
    "static int find_name_in_exports( HMODULE module, const IMAGE_EXPORT_DIRECTORY *exports, const char *name )":
      "static int search_exports( HMODULE module, const IMAGE_EXPORT_DIRECTORY *exports, const char *name, WORD *hint )",
    "if (!(res = strcmp( ename, name ))) return ordinals[pos];":
      "if (!(res = strcmp( ename, name ))) { if (hint && pos < 65535) *hint = pos + 1; return ordinals[pos]; }",
    "    /* first check the hint */":
      `    static WORD recent[256];
    WORD *slot = NULL;
    if (hint < 0 && context->dynamic)
    {
        ULONG_PTR key = (ULONG_PTR)name;
        slot = recent + ((key ^ (key >> 8) ^ ((ULONG_PTR)context->module >> 16)) & 255);
        hint = (int)*slot - 1;
    }
    /* first check the hint */`,
    "ordinal = find_name_in_exports( context->module, context->exports, name )":
      "ordinal = search_exports( context->module, context->exports, name, slot )",
    "    return find_ordinal_export( context, ordinal, proc );\n}":
      `    return find_ordinal_export( context, ordinal, proc );
}

static int find_name_in_exports( HMODULE module, const IMAGE_EXPORT_DIRECTORY *exports, const char *name )
{
    return search_exports( module, exports, name, NULL );
}`,
    [nativeCall]: "return enter_dll( proc, module, reason, reserved );",
    "*ret = proc;": "*ret = guest_system_export(context, ordinal, proc);",
    "load_dll( load_path, buffer, 0, &wmImp, system )": "mapped_dll( buffer, wm, &wmImp, TRUE )",
    // A missing, recognized system module contributes only dormant IAT
    // entries. Wine already supports modules without an export directory.
    "context.module = wmImp->ldr.DllBase;": "context.module = wmImp ? wmImp->ldr.DllBase : NULL;",
    "if (!(context.exports = RtlImageDirectoryEntryToData( context.module, TRUE,":
      "if (!context.module || !(context.exports = RtlImageDirectoryEntryToData( context.module, TRUE,",
    // API Set parent aliases describe the module issuing this particular
    // forward, not the EXE/DLL whose IAT is being bound. The import context
    // still retains the original importer for dependency accounting.
    "build_import_name( context.importer, mod_name, forward, end - forward )":
      "build_import_name( get_modref( context.module ), mod_name, forward, end - forward )",
    "load_dll( context.load_path, mod_name, 0, &wm, imp->system )": "mapped_dll( mod_name, imp, &wm, FALSE )",
    "if (alloc_tls_slot( &wm->ldr )) wm->ldr.TlsIndex = -1;":
      "if ((status = mapped_tls_slot( &wm->ldr ))) return status;",
    "NtUnmapViewOfSection( NtCurrentProcess(), wm->ldr.DllBase );":
      "release_mapped_image( (ULONG_PTR)wm->ldr.DllBase );",
    "HANDLE thread = NULL, next;": "LIST_ENTRY *thread;",
    [String.raw`while (!NtGetNextThread( GetCurrentProcess(), thread, THREAD_QUERY_LIMITED_INFORMATION, 0, 0, &next ))
    {
        THREAD_BASIC_INFORMATION tbi;
        TEB *teb;

        if (thread) NtClose( thread );
        thread = next;
        if (NtQueryInformationThread( thread, ThreadBasicInformation, &tbi, sizeof(tbi), NULL ) || !tbi.TebBaseAddress)
        {
            ERR( "NtQueryInformationThread failed.\n" );
            continue;
        }
        teb = tbi.TebBaseAddress;`]:
      `for (thread = tls_threads.Flink; thread != &tls_threads; thread = thread->Flink)
    {
        TEB *teb = CONTAINING_RECORD( thread, TEB, TlsLinks );`,
    'HandleToULong(tbi.ClientId.UniqueThread) );':
      'HandleToULong(teb->ClientId.UniqueThread) );',
    '    if (thread) NtClose( thread );\n\n    *(DWORD *)dir->AddressOfIndex':
      '    *(DWORD *)dir->AddressOfIndex',
    'size + dir->SizeOfZeroFill ))) return -1;':
      'size + dir->SizeOfZeroFill ))) return FALSE;',
    '    if ((pointers = NtCurrentTeb()->ThreadLocalStoragePointer))\n    {':
      '    if ((pointers = NtCurrentTeb()->ThreadLocalStoragePointer))\n    {\n        RtlAcquireSRWLockExclusive( &dynamic_tls_lock );\n        RemoveEntryList( &NtCurrentTeb()->TlsLinks );\n        RtlReleaseSRWLockExclusive( &dynamic_tls_lock );',
    [`if (!RtlCreateUnicodeStringFromAsciiz(&mod, name))
        {
            nts = STATUS_NO_MEMORY;
            goto fail;
        }
        nts = LdrLoadDll(NULL, 0, &mod, phmod);
        RtlFreeUnicodeString(&mod);`]: "nts = mapped_load_ascii( name, get_modref(base), phmod );",
    "return dllhook(4, &delayinfo);": "return (void *)enter_delay_hook( (ULONG_PTR)dllhook, 4, (ULONG_PTR)&delayinfo );",
    "return syshook(name, (const char *)ord);":
      "return syshook ? (void *)enter_delay_hook( (ULONG_PTR)syshook, (ULONG_PTR)name, ord ) : NULL;",
    "return syshook(name, (const char *)iibn->Name);":
      "return syshook ? (void *)enter_delay_hook( (ULONG_PTR)syshook, (ULONG_PTR)name, (ULONG_PTR)iibn->Name ) : NULL;",

  };
  const anchor = "static NTSTATUS process_attach( LDR_DDAG_NODE *node, LPVOID lpReserved );";
  loader = loader.replaceAll(
    anchor,
    () =>
      anchor +
      `
static NTSTATUS mapped_dll(const WCHAR *, WINE_MODREF *, WINE_MODREF **, BOOL);
static FARPROC guest_system_export(const struct import_context *, DWORD, FARPROC);
static NTSTATUS mapped_load_ascii(const char *, WINE_MODREF *, HMODULE *);
extern ULONG_PTR enter_delay_hook(ULONG_PTR, ULONG_PTR, ULONG_PTR);
/* List mutations hold loader_section, then dynamic_tls_lock. PE TLS
 * enumeration uses the former, dynamic TlsFree uses the latter. */
static LIST_ENTRY tls_threads;
static RTL_SRWLOCK dynamic_tls_lock;
static NTSTATUS mapped_tls_slot(LDR_DATA_TABLE_ENTRY *);
extern void release_mapped_image(ULONG_PTR);
static ULONG_PTR missing_import(WINE_MODREF *, WINE_MODREF *, const char *, const char *);
`,
  );
  for (const [original, replacement] of Object.entries(hooks)) {
    if (loader.split(original).length - 1 !== 1) {
      throw new Error(`Unexpected Wine loader source: ${original}`);
    }
    loader = loader.replaceAll(original, () => replacement);
  }
  for (const [site, replacement] of [
    ["allocate_stub( name, IntToPtr(ordinal) )", "missing_import(wm, wmImp, name, IntToPtr(ordinal))"],
    ["allocate_stub( name, (const char*)pe_name->Name )", "missing_import(wm, wmImp, name, (const char*)pe_name->Name)"],
  ]) {
    if (loader.split(site).length !== 3) throw new Error("Unexpected Wine missing import site");
    loader = loader.replaceAll(site, replacement);
  }
  const startup = loader.slice(
    indexOf(loader, "peb->LdrData            = &ldr;"),
    indexOf(loader, "        init_user_process_params();"),
  );
  // start_process owns the single TLS directory allocation and publishes it
  // together with the other initialized state. Do not take a second global
  // allocation here from the native Wine bootstrap prefix.
  const tlsAllocation = `        if (!(tls_dirs = RtlAllocateHeap( GetProcessHeap(), HEAP_ZERO_MEMORY, tls_module_count * sizeof(*tls_dirs) )))
            NtTerminateProcess( GetCurrentProcess(), STATUS_NO_MEMORY );

`;
  if (startup.split(tlsAllocation).length !== 2) throw Error("Unexpected Wine startup TLS allocation");
  const version=readText(join(dll,"version.c"));
  const versionStart=indexOf(version,"    NtCurrentTeb()->Peb->OSMajorVersion =");
  const versionEnd=indexOf(version,"\n\n",versionStart);
  writeFileSync(join(work, "wine-peb.inc"), startup.replace(tlsAllocation, "") +
    "    static const RTL_OSVERSIONINFOEXW profile =\n"+defaultVersionProfile(version)+";\n" +
    version.slice(versionStart,versionEnd).replaceAll("NtCurrentTeb()->Peb->","peb->")
      .replaceAll("current_version->","profile.")+"\n");
  writeFileSync(join(work, "wine-api-set.inc"),
    apiSetHeader(readText(join(dll, "../apisetschema/apisetschema.spec"))));
  const pathSource = readText(join(dll, "path.c"));
  const collapse = indexOf(pathSource, "static inline void collapse_path(");
  loader += "\n" + pathSource.slice(collapse, indexOf(pathSource, "\n}", collapse) + 2);
  writeFileSync(unit, '#include "loader-platform.h"\n' + loader + '\n#include "loader-port.c"\n');
  function functions(filename, names) {
    const source = readText(filename);
    const result = [];
    for (const name of names) {
      const pattern = "^[\\w *]+ (?:WINAPI|__cdecl|CDECL) (?:DECLSPEC_HOTPATCH )?" + name + "\\s*\\(.*?^}";
      const match = new RegExp(pattern, "ms").exec(source);
      if (!match) {
        throw new Error(`Missing Wine function ${name} in ${basename(filename)}`);
      }
      result.push(match[0]);
    }
    return result.join("\n");
  }
  // The guest has no SQM enrollment. Use Wine's default opt-out policy.
  appendFileSync(unit, "\n" + functions(join(dll, "misc.c"), ["WinSqmIsOptedIn"]) + "\n");
  const staticFunctionTable = functions(join(dll, "unwind.c"), ["RtlLookupFunctionTable"]);
  const tableEntry = "PRUNTIME_FUNCTION WINAPI RtlLookupFunctionTable(";
  if (staticFunctionTable.split(tableEntry).length !== 2)
    throw Error("Unexpected Wine image exception-table lookup");
  // The AMD64 guest has Wine's module index and mapped PE directories;
  // this exposes image tables only, not dynamic tables or unwinding.
  appendFileSync(unit, '\n' + staticFunctionTable.replace(tableEntry,
    "static PRUNTIME_FUNCTION mapped_function_table(") + `
C_ASSERT(sizeof(RUNTIME_FUNCTION) == 12);
PRUNTIME_FUNCTION WINAPI RtlLookupFunctionTable(ULONG_PTR pc, ULONG_PTR *base, ULONG *len)
{
    PRUNTIME_FUNCTION table;
    RtlEnterCriticalSection(&loader_section);
    table = mapped_function_table(pc, base, len);
    RtlLeaveCriticalSection(&loader_section);
    return table;
}
`);
  const unwindLookup = join(work, "guest-unwind-lookup.c");
  const unwindSource = readText(join(dll, "unwind.c"));
  const amd64Unwind = between(unwindSource, "\n * x86-64 support\n", "\n#endif  /* __x86_64__ */");
  const dynamicTables = between(unwindSource, "struct dynamic_unwind_entry\n",
    "\n\n/**********************************************************************\n *              RtlLookupFunctionTable");
  const dynamicCall = "ret = entry->callback( pc, entry->context );";
  if (dynamicTables.split(dynamicCall).length !== 2)
    throw Error("Unexpected Wine dynamic function-table callback");
  // Keep Wine's AMD64 instruction/metadata interpreter for caller-owned
  // guest CONTEXT records; no live frame restoration or handler dispatch.
  const renderUnwind = (name) => between(amd64Unwind, name, "\n}") + "\n}";
  const bounded = guardStackOperands(
    between(amd64Unwind, "union handler_data\n", "static RUNTIME_FUNCTION *find_function_info("),
    renderUnwind("NTSTATUS WINAPI RtlVirtualUnwind2("),
  );
  // Wine's native compiler defines __x86_64__ around these PE ABI flags.
  // Select just the AMD64 constants for the Wasm compilation.
  const unwindFlags = readText(join(dll, "../../include/winnt.h")).match(
    /^#define UNW_FLAG_NHANDLER[^\n]+\n#define UNW_FLAG_EHANDLER[^\n]+\n#define UNW_FLAG_UHANDLER[^\n]+\n#define UNW_FLAG_CHAININFO[^\n]+/m);
  if (!unwindFlags) throw Error("Missing Wine AMD64 unwind flags");
  appendFileSync(unit, `
${unwindFlags[0]}
NTSTATUS execute_seh_bounded_wine_step(ULONG_PTR, ULONG_PTR, RUNTIME_FUNCTION *,
    CONTEXT *, void **, ULONG_PTR *, ULONG_PTR *, ULONG_PTR *, PEXCEPTION_ROUTINE *);
#include "static-unwind.c"
`);
  writeFileSync(unwindLookup,
    unwindSource.slice(0, indexOf(unwindSource, "#ifndef __i386__")) +
    '#include "ntstatus.h"\n#include "winbase.h"\n#include "wine/list.h"\n' +
    unwindFlags[0] + "\nWINE_DEFAULT_DEBUG_CHANNEL(unwind);\n" +
    'extern ULONG_PTR enter_delay_hook(ULONG_PTR, ULONG_PTR, ULONG_PTR);\n' +
    dynamicTables.replace(dynamicCall,
      "ret = (RUNTIME_FUNCTION *)enter_delay_hook( (ULONG_PTR)entry->callback, pc, (ULONG_PTR)entry->context );") +
    "\nC_ASSERT(sizeof(CONTEXT) == 0x4d0);\n" + boundedUnwindHelpers + bounded.helpers + [
      "static RUNTIME_FUNCTION *find_function_info(",
      "PRUNTIME_FUNCTION WINAPI RtlLookupFunctionEntry(",
      "BOOLEAN CDECL RtlAddFunctionTable(",
    ].map(renderUnwind).join("\n") + "\n" + bounded.unwind + "\n" +
    renderUnwind("PEXCEPTION_ROUTINE WINAPI RtlVirtualUnwind(") + boundedUnwindEntry + `
NTSTATUS execute_seh_bounded_wine_step(ULONG_PTR base, ULONG_PTR pc, RUNTIME_FUNCTION *function,
    CONTEXT *context, void **data, ULONG_PTR *frame, ULONG_PTR *low, ULONG_PTR *high,
    PEXCEPTION_ROUTINE *handler)
{
    return RtlVirtualUnwind2(UNW_FLAG_EHANDLER, base, pc, function, context, NULL, data,
                             frame, NULL, low, high, handler, 0);
}
`);
  let sync = functions(join(dll, "sync.c"), [
    "RtlInitializeCriticalSectionEx",
    "RtlTryEnterCriticalSection",
    "RtlEnterCriticalSection",
    "RtlLeaveCriticalSection",
    "RtlInitializeSListHead",
    "RtlQueryDepthSList",
    "RtlInterlockedFlushSList",
    "RtlInterlockedPushEntrySList",
    "RtlInterlockedPopEntrySList",
  ]);
  let syncSource = readText(join(dll, "sync.c"));
  const runOnce = adaptRunOnce(functions(join(dll, "sync.c"), ["RtlRunOnceBeginInitialize", "RtlRunOnceComplete"]));
  const futex = syncSource.slice(
    indexOf(syncSource, "struct futex_entry\n"),
    indexOf(
      syncSource,
      "/***********************************************************************",
      indexOf(syncSource, "static BOOL compare_addr"),
    ),
  );
  const semaphore = syncSource.slice(
    indexOf(syncSource, "static inline HANDLE get_semaphore"),
    indexOf(syncSource, "static ULONG crit_sect_default_flags"),
  );
  const debugInfo = syncSource.slice(
    indexOf(syncSource, "static BOOL crit_section_has_debuginfo"),
    indexOf(syncSource, "static const char *crit_section_get_name"),
  );
  sync +=
    "\n" +
    futex +
    functions(join(dll, "sync.c"), ["RtlWaitOnAddress", "RtlWakeAddressSingle", "RtlWakeAddressAll"]) +
    "\n" +
    runOnce +
    "\n" +
    syncSource.slice(indexOf(syncSource, "struct srw_lock\n"), indexOf(syncSource, "/* RtlWaitOnAddress()")) +
    "\n" +
    debugInfo +
    semaphore +
    syncSource.slice(indexOf(syncSource, "static ULONG crit_sect_default_flags"),
      indexOf(syncSource, "\n}", indexOf(syncSource, "static ULONG crit_sect_default_flags")) + 2) +
    "\n" +
    functions(join(dll, "sync.c"), ["RtlDeleteCriticalSection", "RtlInitializeCriticalSection",
      "RtlSetCriticalSectionSpinCount", "RtlIsCriticalSectionLockedByThread"]) +
    "\n" +
    functions(join(dll, "sync.c"), ["RtlpWaitForCriticalSection", "RtlpUnWaitCriticalSection"]);
  writeFileSync(
    join(work, "wine-sync.inc"),
    "C_ASSERT(sizeof(RTL_CRITICAL_SECTION) == 40);\n" +
    sync + "\n" + functions(join(dll, "thread.c"), ["RtlGetNtGlobalFlags", "_errno", "RtlGetThreadErrorMode", "RtlSetThreadErrorMode"]),
  );
  const thread = readText(join(dll, "thread.c"));
  const fls = thread.slice(indexOf(thread, "static GLOBAL_FLS_DATA fls_data"));
  const callbackSites = [
    "callback( fls->fls_data_chunks[chunk_index][idx + 1] );",
    "callback( fls->fls_data_chunks[i][index + 1] );",
  ];
  let guestFls = fls;
  for (const site of callbackSites) {
    if (guestFls.split(site).length !== 2) throw new Error("Unexpected Wine FLS callback layout");
    const value = site.slice("callback( ".length, -3);
    guestFls = guestFls.replace(site, "enter_fls_callback((ULONG_PTR)callback, (ULONG_PTR)" + value + ");");
  }
  writeFileSync(join(work, "wine-fls.inc"), guestFls);
  const strings = join(work, "wine-strings.c");
  writeFileSync(
    strings,
    // The Wine header maps these four public names to the CRT in callers.
    // Keep their actual exported bodies in the generated NTDLL unit.
    "#undef RtlCopyMemory\n#undef RtlMoveMemory\n#undef RtlFillMemory\n#undef RtlZeroMemory\n" +
    functions(join(dll, "string.c"), [
      "RtlCopyMemory",
      "RtlMoveMemory",
      "RtlFillMemory",
      "RtlZeroMemory",
      "RtlCompareMemory",
      "RtlCompareMemoryUlong",
      "RtlFillMemoryUlong",

      "strcmp",
      "tolower",
      "_strnicmp",
      "_stricmp",
      "strlen",
      "memcmp",
      "memmove",
      "strcpy",
      "strrchr",
      "_atoi64",
      "atoi",
    ]) +
      "\n" +
      functions(join(dll, "wcstring.c"), [
        "wcslen",
        "wcscat",
        "wcscmp",
        "wcsncmp",
        "wcsrchr",
        "wcschr",
        "wcscpy",
        "_wcsnicmp",
      ]).replaceAll("_wcsnicmp(", "wcsnicmp("),
  );
  const crt = join(dirname(dll), "msvcrt");
  const console = join(work, "wine-console.c");
  const locks = readText(join(crt, "lock.c"));
  const lockTable = locks.slice(indexOf(locks, "typedef struct"), indexOf(locks, "#if _MSVCR_VER == 110"));
  const con = readText(join(crt, "console.c"));
  const lockMacros = con.slice(
    indexOf(con, "#define LOCK_CONSOLE"),
    indexOf(con, "static HANDLE MSVCRT_console_in"),
  );
  const openOutput = con.slice(
    indexOf(con, "static HANDLE msvcrt_output_console"),
    indexOf(con, "/* INTERNAL: Free console handles"),
  );
  const validators =
    readText(join(crt, "msvcrt.h")).match(/^#define MSVCRT_(?:INVALID_PMT|CHECK_PMT_ERR|CHECK_PMT)\(.*$/gm) ??
    [];
  writeFileSync(
    console,
    '#include "console-port.h"\n' +
      lockTable +
      lockMacros +
      "static HANDLE MSVCRT_console_out;\n" +
      openOutput +
      functions(join(crt, "errno.c"), ["_invalid_parameter"]) +
      "\n" +
      validators.join("\n") +
      "\n" +
      functions(join(dirname(dll), "kernelbase/console.c"), ["WriteConsoleA"]) +
      "\n" +
      functions(join(crt, "string.c"), ["strchr"]) +
      "\n" +
      functions(join(crt, "console.c"), ["_cputs"]),
  );
  const kernelbase = join(dirname(dll), "kernelbase", "process.c");
  const process = readText(kernelbase);
  // Only the Unicode entry point is exported in this console profile.
  const assignment = /^    command_lineW = .*?;$/m.exec(process)[0];
  writeFileSync(
    join(work, "wine-command.inc"),
    "static WCHAR *command_lineW;\nstatic void init_command_line(RTL_USER_PROCESS_PARAMETERS *params) {\n" +
      assignment +
      "\n}\n" +
      functions(kernelbase, ["GetCommandLineW"]),
  );
  const procApi = join(work, "win-process.c");
  const kb = join(dirname(dll), "kernelbase");
  function between(source, start, end) {
    const a = indexOf(source, start);
    return source.slice(a, indexOf(source, end, a));
  }
  // Keep the upstream command-line search, NT attributes, result publication and
  // cleanup. Token attributes are checked against the guest primary identity
  // by the NT bridge. The broker attaches inherited pipes and ConDrv sessions.
  function staticFunction(prefix) {
    return between(process, prefix, "\n}") + "\n}\n";
  }
  let internal = functions(kernelbase, ["CreateProcessInternalW"]);
  const validation = `
    if (!startup_info || !info || (!app_name && !cmd_line)) return set_ntstatus(STATUS_INVALID_PARAMETER);
    /* RtlInitUnicodeString may truncate a string that cannot include a
     * terminator. Reject it before building the child parameters. */
    if (cmd_line)
        for (unsigned int i=0;cmd_line[i];i++)
            if (i==32766) return set_ntstatus(STATUS_NAME_TOO_LONG);
    /* Wine initializes new guest processes at PROCESS_PRIOCLASS_NORMAL.
     * An explicit request for the same class needs no server override. */
    if (process_attr || thread_attr || new_token || (env && !(flags & CREATE_UNICODE_ENVIRONMENT)) ||
        (startup_info->dwFlags & ~(STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW|STARTF_USECOUNTCHARS|STARTF_USEFILLATTRIBUTE|
                                  STARTF_FORCEOFFFEEDBACK)) ||
        (flags & ~(CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT|EXTENDED_STARTUPINFO_PRESENT|CREATE_NEW_PROCESS_GROUP|
                   DETACHED_PROCESS|CREATE_NO_WINDOW|CREATE_NEW_CONSOLE|NORMAL_PRIORITY_CLASS))) return set_ntstatus(STATUS_NOT_SUPPORTED);
    if (flags & EXTENDED_STARTUPINFO_PRESENT) {
        if (startup_info->cb<sizeof(STARTUPINFOEXW)) return set_ntstatus(STATUS_INVALID_PARAMETER);
        const struct _PROC_THREAD_ATTRIBUTE_LIST *list=((STARTUPINFOEXW *)startup_info)->lpAttributeList;
        if (list && list->count>list->size) return set_ntstatus(STATUS_INVALID_PARAMETER);
        /* DEP is permanent in the virtual address space. Reject requests
         * for policies this runtime cannot enforce. */
        for (ULONG i=0;list && i<list->count;i++) {
            if (list->attrs[i].attr==PROC_THREAD_ATTRIBUTE_HANDLE_LIST) {
                if (!inherit || !list->attrs[i].size || list->attrs[i].size%sizeof(HANDLE))
                    return set_ntstatus(STATUS_INVALID_PARAMETER);
            } else if (list->attrs[i].attr==PROC_THREAD_ATTRIBUTE_JOB_LIST) {
                if (!list->attrs[i].value || list->attrs[i].size!=sizeof(HANDLE))
                    return set_ntstatus(STATUS_NOT_SUPPORTED);
            } else if (list->attrs[i].attr==PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY) {
                if (!list->attrs[i].value || (list->attrs[i].size!=4 && list->attrs[i].size!=8))
                    return set_ntstatus(STATUS_INVALID_PARAMETER);
            } else if (list->attrs[i].attr==PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY) {
                DWORD64 mask[2]={0};
                SIZE_T size=list->attrs[i].size;
                if (!list->attrs[i].value || (size!=4 && size!=8 && size!=16))
                    return set_ntstatus(STATUS_INVALID_PARAMETER);
                memcpy(mask,list->attrs[i].value,size);
                /* The guest CPU has no CET shadow stack. An explicit OFF
                 * describes its existing state. ON, STRICT and unrelated
                 * policies still require capabilities we do not have. */
                if ((mask[0]&~(DWORD64)PROCESS_CREATION_MITIGATION_POLICY_DEP_ENABLE) ||
                    (mask[1] && mask[1]!=PROCESS_CREATION_MITIGATION_POLICY2_CET_USER_SHADOW_STACKS_ALWAYS_OFF))
                    return set_ntstatus(STATUS_NOT_SUPPORTED);
            } else if (list->attrs[i].attr!=PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE)
                return set_ntstatus(STATUS_NOT_SUPPORTED);
        }
    }
`;
  internal =
    internal.slice(0, indexOf(internal, "    /* Warn if unsupported")) +
    internal.slice(indexOf(internal, "    info->hThread"));
  internal =
    internal.slice(0, indexOf(internal, "    if (flags & (DEBUG_PROCESS")) +
    internal.slice(indexOf(internal, "    if (flags & EXTENDED_STARTUPINFO_PRESENT)"),
                   indexOf(internal, "    if (flags & DEBUG_ONLY_THIS_PROCESS) nt_flags")) +
    internal.slice(indexOf(internal, "    if (flags & CREATE_SUSPENDED) nt_flags"));
  internal =
    internal.slice(0, indexOf(internal, "    switch (status)")) +
    internal.slice(indexOf(internal, "    if (!status)"));
  internal = internal.replaceAll(
    "    /* Process the AppName",
    () => validation + "    /* Process the AppName",
  );
  const create = staticFunction("static NTSTATUS create_nt_process(")
    .replace("        case PROC_THREAD_ATTRIBUTE_JOB_LIST:", [
      "        case PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY:",
      "            attr->Attributes[pos].Attribute = PS_ATTRIBUTE_CHILD_PROCESS_POLICY;",
      "            attr->Attributes[pos].Size = attrs->attrs[i].size;",
      "            attr->Attributes[pos].ValuePtr = attrs->attrs[i].value;",
      "            attr->Attributes[pos++].ReturnLength = NULL;",
      "            break;",
      "        case PROC_THREAD_ATTRIBUTE_JOB_LIST:",
    ].join("\n"));
  let params = between(
    process,
    "static RTL_USER_PROCESS_PARAMETERS *create_process_params",
    "struct proc_thread_attr",
  );
  // File names refer to the browser catalog and the only current directory is C:\\.
  params =
    params.slice(0, indexOf(params, "    if (!GetLongPathNameW")) +
    `
    if (!catalog_path(filename, imagepath, MAX_PATH)) return NULL;
    newdirW.Buffer = NULL;
` +
    params.slice(indexOf(params, "    RtlInitUnicodeString( &imageW"));
  syncSource = readText(join(kb, "sync.c"));
  const timeout = between(syncSource, "static inline LARGE_INTEGER *get_nt_timeout", "\n}") + "\n}\n";
  const stdHandle = between(syncSource, "static HANDLE normalize_std_handle", "\n}") + "\n}\n";
  const envSetter = functions(kernelbase, ["SetEnvironmentVariableW"]);
  const envStatus = "return set_ntstatus( status );";
  if (envSetter.split(envStatus).length !== 2) throw Error("Unexpected Wine environment status mapping");
  // process-port.h intentionally uses a no-TEB status lookup for its
  // shared Win32 adapters. The pinned setter also writes LastStatusValue;
  // preserve it here without changing the other adapters.
  const guestEnvSetter = envSetter.replace(envStatus,
    "if (status) RtlSetLastWin32ErrorAndNtStatusFromNtStatus( status );\n    return !status;");
  writeFileSync(
    procApi,
    '#include "process-port.h"\n' +
      // These wrappers share the guest PEB and locks with Wine ntdll/env.c.
      staticFunction("static inline SIZE_T get_env_length") +
      functions(kernelbase, [
        "GetEnvironmentVariableW",
        "ExpandEnvironmentStringsW",
        "GetEnvironmentStringsW",
        "SetEnvironmentStringsW",
        "FreeEnvironmentStringsW",
      ]) +
      guestEnvSetter +
      "\n" +
      staticFunction("static WCHAR *get_file_name") +
      params +
      between(process, "struct proc_thread_attr", "static NTSTATUS create_nt_process(") +
      create +
      internal +
      "\n" +
      functions(kernelbase, [
        "CreateProcessW",
        "CreateProcessAsUserW",
        "GetExitCodeProcess",
        // The existing constrained NT bridge accepts only the guest self
        // pseudo handle (the null form is private to orderly ExitProcess).
        "TerminateProcess",
        "CloseHandle",
        "GetStdHandle",
        "kernelbase_GetCurrentProcessId",
      ]) +
      "\n" +
      timeout +
      stdHandle +
      "\n" +
      functions(join(kb, "thread.c"), [
        "CreateThread",
        "CreateRemoteThread",
        "CreateRemoteThreadEx",
        "GetExitCodeThread",
        "ResumeThread",
        "kernelbase_GetCurrentThreadId",
      ])
        .replace("for (i = 0; i < attributes->count; i++)", [
          "if (attributes->count > attributes->size || attributes->count > 1)",
          "        { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }",
          "        for (i = 0; i < attributes->count; i++)",
        ].join("\n"))
        .replace("group_affinity = attributes->attrs[i].value;", [
          "if (attributes->attrs[i].size != sizeof(*group_affinity) || !attributes->attrs[i].value)",
          "                { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }",
          "                group_affinity = attributes->attrs[i].value;",
        ].join("\n"))
        .replace(/FIXME\("thread attributes %Ix ignored.*;/,
          "SetLastError(ERROR_NOT_SUPPORTED); return NULL;") +
      functions(join(kb,"thread.c"),["SuspendThread"]).replace(
        /    \/\* NT in Win9x mode[\s\S]+?        return 0;\n\n/,"") +
      "\n" +
      functions(join(kb, "sync.c"), ["WaitForSingleObjectEx", "WaitForSingleObject"]) +
      "\n" +
      functions(join(dll, "thread.c"), ["RtlExitUserThread"]),
  );
  const printfSource = join(dll, "printf.c");
  const printf = readText(printfSource);
  const printfUnit = join(work, "guest-printf.c");
  // Keep Wine's formatter and NLS, but use the Win64 slot ABI rather than
  // asking Clang to interpret an emulated Win64 va_list using the Wasm ABI.
  writeFileSync(
    printfUnit,
    printf.slice(0, indexOf(printf, "#include")) +
      '#include "winbase.h"\n#include "winternl.h"\n' +
      `
_Static_assert(sizeof(void *) == 8 && sizeof(wchar_t) == 2, "Wine printf needs the AMD64 guest layout");
typedef const unsigned char *guest_win64_va_list;
#define va_list guest_win64_va_list
#undef va_arg
#define va_arg(list, type) ({ \\
    _Static_assert(sizeof(type) <= 8, "Unexpected Win64 printf argument"); \\
    type value; \\
    memcpy(&value, ((list) += 8) - 8, sizeof(value)); \\
    value; \\
})
` +
      printf.slice(indexOf(printf, "typedef struct pf_flags_t"), indexOf(printf, "/*********************************************************************")) +
      functions(printfSource, ["_vsnprintf", "_vsnwprintf"])
        .replace(/\b_vsnprintf\b/g, "guest_vsnprintf")
        .replace(/\b_vsnwprintf\b/g, "guest_vsnwprintf") +
      "\n",
  );
  const actctx = join(work, "guest-actctx.c");
  const actctxSource = readText(join(dll, "actctx.c")).replaceAll(
    /swprintf\(([^,]+), ([^,]+), L"%u\.%u\.%u\.%u",\s*/g, "actctx_version($1, $2, ",
  ).replace("    LdrUnlockLoaderLock(0, magic);\n    return status;\n}\n\nstatic struct assembly *add_assembly",
    "    LdrUnlockLoaderLock(0, magic);\n    return status ? wow64_actctx_filename(module,str,extra_len,status) : status;\n}\n\nstatic struct assembly *add_assembly");
  // Start with a mapped PE resource. File opens/mappings and dependency
  // probing need an NT file service, not direct access to the browser host.
  const createStart = indexOf(actctxSource, "NTSTATUS WINAPI RtlCreateActivationContext(");
  const openStart = indexOf(actctxSource, "    /* open file only", createStart);
  const loaderStart = indexOf(actctxSource, "    acl.actctx = actctx;", openStart);
  const parseStart = indexOf(actctxSource, "    if (pActCtx->dwFlags & ACTCTX_FLAG_RESOURCE_NAME_VALID)\n", loaderStart);
  const releaseStart = indexOf(actctxSource, "    free_depend_manifests( &acl );", parseStart);
  writeFileSync(actctx, '#include "actctx-platform.h"\n' +
    actctxSource.slice(0, createStart) + '#include "actctx-controls.h"\n' +
    actctxSource.slice(createStart, openStart) +
    `    if (!(pActCtx->dwFlags & ACTCTX_FLAG_RESOURCE_NAME_VALID) ||
        !(pActCtx->dwFlags & ACTCTX_FLAG_HMODULE_VALID))
    {
        status = STATUS_NOT_SUPPORTED;
        goto error;
    }

` +
    actctxSource.slice(loaderStart, parseStart) +
    `    status = get_manifest_in_module( &acl, NULL, NULL, directory, FALSE, pActCtx->hModule,
                                     pActCtx->lpResourceName, lang );
    if (!status)
    {
        for (unsigned int i = 0; i < acl.num_dependencies; ++i)
            if (load_controls_assembly(&acl, &acl.dependencies[i], pActCtx->hModule) &&
                !acl.dependencies[i].optional)
            {
                status = STATUS_SXS_CANT_GEN_ACTCTX;
                break;
            }
    }
` +
    actctxSource.slice(releaseStart).replace("    if (file) NtClose( file );\n    actctx_release", "    actctx_release"));
  const resource = join(work, "guest-resource.c");
  writeFileSync(resource, '#include "actctx-platform.h"\n' +
    readText(join(dll, "resource.c")).replace(
      "count = get_resource_lcids( list, ARRAY_SIZE(list), info->Language );",
      "count = guest_resource_lcids( list, info->Language );",
    ));
  appendFileSync(actctx, '\n#include "../../process/layout.h"\n' +
    '#define user_shared_data ((const KUSER_SHARED_DATA *)EXECUTE_SHARED_USER_DATA)\n' +
    functions(join(dll, "time.c"), ["NtGetTickCount"]));
  const bitmap = join(work, "guest-rtl-bitmap.c");
  const bitmapSource = readText(join(dll, "rtlbitmap.c"));
  // The MinGW intrinsics header is not a Wasm header; clang lowers this
  // one architecture-neutral operation to i32.popcnt.
  if (bitmapSource.split("#include <intrin.h>").length !== 2)
    throw new Error("Unexpected Wine RTL bitmap intrinsics");
  writeFileSync(bitmap, bitmapSource.replace(
    "#include <intrin.h>", "#define __popcnt(value) __builtin_popcount((unsigned)(value))",
  ));
  appendFileSync(bitmap, "\nvoid WINAPI RtlSetBit(RTL_BITMAP *bitmap, ULONG bit) { RtlSetBits(bitmap, bit, 1); }\n");
  appendFileSync(bitmap, `
ULONG_PTR WINAPI RtlNumberOfSetBitsUlongPtr(ULONG_PTR value)
{
    return __builtin_popcountll(value);
}
`);
  const locale = join(work, "guest-locale.c");
  const localeSource = readText(join(dll, "locale.c"));
  // Unlike a native Wine process, the bundled guest may never install host
  // NLS tables. Set Wine's own ordinal BMP tables as its initial case mappings.
  // Keep the existing UTF-8 code pages; an explicit Wine NLS reset still wins.
  const caseData = readFileSync(join(dll, "../../nls/l_intl.nls"));
  const caseWords = Array.from({ length: caseData.length / 2 },
    (_, offset) => caseData.readUInt16LE(offset * 2));
  const lowerOffset = caseWords[1] + 2;
  if (caseData.length % 2 || caseWords[0] !== 1 || lowerOffset < 258 ||
      lowerOffset + 256 > caseWords.length ||
      lowerOffset + caseWords[lowerOffset - 1] - 1 !== caseWords.length)
    throw new Error("Unexpected Wine ordinal case table");
  const caseInitializer = "static NLSTABLEINFO nls_info = { { CP_UTF8 }, { CP_UTF8 } };";
  if (localeSource.split(caseInitializer).length !== 2)
    throw new Error("Unexpected Wine RTL locale initializer");
  const normLoader = between(localeSource, "static NTSTATUS load_norm_table", "\nstatic PEB64 *get_peb64");
  const mapNorm = "NtGetNlsSectionPtr( NLS_SECTION_NORMALIZE, form, NULL, (void **)&data, &size )";
  const unmapNorm = "NtUnmapViewOfSection( GetCurrentProcess(), data )";
  if (normLoader.split(mapNorm).length !== 2 || normLoader.split(unmapNorm).length !== 3)
    throw Error("Unexpected Wine RTL normalization section backend");
  const portedLocale = localeSource.replace(normLoader, `
extern NTSTATUS loadWineNormalization(ULONG form, void **data, SIZE_T *size);
extern void discardWineNormalization(void *data);
` + normLoader.replace(mapNorm, "loadWineNormalization( form, (void **)&data, &size )")
                .replaceAll(unmapNorm, "discardWineNormalization( data )"));
  /* Keep Wine's punycode decoder within signed arithmetic and Unicode scalar
   * bounds before it uses the decoded value to index normalization data. */
  let boundedIdnLocale = portedLocale;
  for (const name of ["RtlIdnToAscii", "RtlIdnToNameprepUnicode", "RtlIdnToUnicode"]) {
    const signature = indexOf(boundedIdnLocale, "NTSTATUS WINAPI " + name + "(");
    const body = indexOf(boundedIdnLocale, "\n{\n", signature) + 3;
    const end = indexOf(boundedIdnLocale, "\n}\n", body);
    let code = boundedIdnLocale.slice(body,end);
    const declarationsEnd = indexOf(code,"\n\n") + 2;
    code = code.slice(0,declarationsEnd) +
      "    if (!dstlen || *dstlen < 0 || (*dstlen && !dst)) return STATUS_INVALID_PARAMETER;\n" +
      code.slice(declarationsEnd);
    /* STD3 checks apply to nonempty labels, including before a terminal dot. */
    if (name === "RtlIdnToNameprepUnicode") {
      const label = "    if ((flags & IDN_USE_STD3_ASCII_RULES) && (buf[start]";
      indexOf(code,"\n"+label);
      code = code.replace("\n"+label,"\n"+label.replace("if ((","if (i > start && ("));
    }
    if (name === "RtlIdnToUnicode") {
      const label = "            if ((flags & IDN_USE_STD3_ASCII_RULES) && (src[start]";
      indexOf(code,label);
      code = code.replace(label,label.replace("if ((","if (end > start && ("));
      for (const [original,guard] of [
        ["        if (delim == start + 3)", "        if (end - start <= 4 || end - start > 63) return STATUS_INVALID_IDN_NORMALIZATION;\n"],
        ["                pos += digit * w;", "                if (digit > (0x7fffffff - pos) / w) return STATUS_INVALID_IDN_NORMALIZATION;\n"],
        ["                w *= BASE - t;", "                if (w > 0x7fffffff / (BASE - t)) return STATUS_INVALID_IDN_NORMALIZATION;\n"],
        ["            n += pos / (buflen + 1);", "            if (pos / (buflen + 1) > 0x10ffff - n) return STATUS_INVALID_IDN_NORMALIZATION;\n"],
        ["            pos %= buflen + 1;", "            if (n >= 0xd800 && n <= 0xdfff) return STATUS_INVALID_IDN_NORMALIZATION;\n"],
      ]) {
        const at = indexOf(code,original);
        code = code.slice(0,at) + guard + code.slice(at);
      }
    }
    boundedIdnLocale = boundedIdnLocale.slice(0,body) + code + boundedIdnLocale.slice(end);
  }
  writeFileSync(locale, boundedIdnLocale.replace(caseInitializer, `
static USHORT guest_ordinal_case[] = {${caseWords.join(",")}};
static NLSTABLEINFO nls_info = {
    .AnsiTableInfo = { CP_UTF8 }, .OemTableInfo = { CP_UTF8 },
    .UpperCaseTable = guest_ordinal_case + 2,
    .LowerCaseTable = guest_ordinal_case + ${lowerOffset},
};`));
  const calendar = join(work, "guest-rtl-calendar.c");
  const time = join(dll, "time.c");
  const timeSource = readText(time);
  // Only deterministic FILETIME conversions: leave Wine's clock and timezone
  // APIs out of this freestanding unit.
  writeFileSync(calendar,
    timeSource.slice(0, indexOf(timeSource, "#include")) +
    between(timeSource, "#define TICKSPERSEC", "/******************************************************************************") +
    functions(time, [
      "RtlTimeToTimeFields", "RtlTimeFieldsToTime", "RtlTimeToElapsedTimeFields",
      "RtlTimeToSecondsSince1970", "RtlTimeToSecondsSince1980",
      "RtlSecondsSince1970ToTime", "RtlSecondsSince1980ToTime",
    ]));
  // Keep the AMD64 integer text functions while leaving the unrelated
  // architecture-specific division routines in Wine's large_int.c unwired.
  const integers = join(work, "guest-rtl-integers.c");
  const largeInt = join(dll, "large_int.c");
  const largeIntSource = readText(largeInt);
  writeFileSync(integers,
    largeIntSource.slice(0, indexOf(largeIntSource, "#include")) +
    '#include <string.h>\n#include "ntstatus.h"\n' +
    functions(largeInt, ["RtlLargeIntegerToChar", "RtlInt64ToUnicodeString"]));
  const rtlStrings = join(work, "guest-rtlstr.c");
  const rtlSource = readText(join(dll, "rtlstr.c"));
  const guidStart = "NTSTATUS WINAPI RtlStringFromGUID(";
  const guidBody = between(rtlSource, guidStart, "\n}");
  const guidFormat = /swprintf\((str->Buffer, str->MaximumLength\/sizeof\(WCHAR\),\s*L"[^"]+"), (guid->Data1,[^;]+)\);/;
  if (!guidFormat.test(guidBody)) throw Error("Unexpected Wine GUID format arguments");
  // IPv6 recognizes the first hexadecimal digit before scanning a number.
  // Reuse Wine's exact unsigned 32-bit scanner without its unreachable
  // leading-whitespace branch (which would need the full Unicode type table).
  const wcStringFile = join(dll, "wcstring.c");
  const wcString = readText(wcStringFile);
  const ipDigits = between(wcString, "static int wctoint( WCHAR c )", "\n}") + "\n}\n";
  const ipNumber = functions(wcStringFile, ["wcstoul"]);
  const scanSpace = "    while (iswspace(*s)) s++;\n";
  const ipEntry = "static BOOL parse_ipv6_component(";
  const ipScan = "wcstoul(*str, &terminator, base)";
  if (ipNumber.split(scanSpace).length !== 2 || rtlSource.split(ipScan).length !== 2 ||
      rtlSource.split(ipEntry).length !== 2)
    throw Error("Unexpected Wine IPv6 numeric scanner");
  const ipv6Helper = ipDigits + ipNumber.replace(scanSpace, "")
    .replace("__msvcrt_ulong __cdecl wcstoul(", "static ULONG guest_ip_number(");
  const adaptedRtl = rtlSource.replace(ipEntry, ipv6Helper + "\n" + ipEntry)
    .replace(ipScan, "guest_ip_number(*str, &terminator, base)");
  // Preserve Wine's address formatting rules, including IPv6 compression
  // and scope/port handling. Only bridge its integer printf arguments via the
  // existing Win64 slots, bounded by the original local buffer's tail.
  const fmtV4W = between(adaptedRtl, "NTSTATUS WINAPI RtlIpv4AddressToStringExW(", "\n}");
  const fmtV4A = between(adaptedRtl, "NTSTATUS WINAPI RtlIpv4AddressToStringExA(", "\n}");
  const fmtV6A = between(adaptedRtl, "NTSTATUS WINAPI RtlIpv6AddressToStringExA(", "\n}");
  if (fmtV4W.split("swprintf(").length !== 3 ||
      fmtV4A.split("sprintf(tmp_ip,").length !== 2 ||
      fmtV4A.split("sprintf(tmp_ip + needed,").length !== 2 ||
      fmtV6A.split("sprintf(p,").length !== 9)
    throw Error("Unexpected Wine IP address formatter");
  const ipFormatSlots = `
#define IP_FORMAT_A(dst, cap, fmt, ...) guest_vsnprintf(dst, cap, fmt, (const unsigned char *)((const UINT64[]){0, __VA_ARGS__} + 1))
#define IP_FORMAT_W(dst, cap, fmt, ...) guest_vsnwprintf(dst, cap, fmt, (const unsigned char *)((const UINT64[]){0, __VA_ARGS__} + 1))
`;
  const formattedRtl = adaptedRtl
    .replace(fmtV4W, () => ipFormatSlots + fmtV4W.replaceAll("swprintf(", "IP_FORMAT_W("))
    .replace(fmtV4A, () => fmtV4A.replace("sprintf(tmp_ip,", "IP_FORMAT_A(tmp_ip, ARRAY_SIZE(tmp_ip),")
       .replace("sprintf(tmp_ip + needed,", "IP_FORMAT_A(tmp_ip + needed, ARRAY_SIZE(tmp_ip) - needed,"))
    .replace(fmtV6A, () => fmtV6A.replaceAll("sprintf(p,", "IP_FORMAT_A(p, sizeof(buffer) - (p - buffer),"));
  // GUID formatting likewise needs only 64-bit integer slots, not a
  // freestanding Clang va_list across the Win64 ABI.
  writeFileSync(rtlStrings, formattedRtl.replace(guidBody,
    "extern int guest_vsnprintf(char *, size_t, const char *, const unsigned char *);\n" +
    "extern int guest_vsnwprintf(WCHAR *, size_t, const WCHAR *, const unsigned char *);\n" +
    guidBody.replace(guidFormat, "guest_vsnwprintf($1,\n" +
      "          (const unsigned char *)(const UINT64[]){$2});")));
  const guestSecurityData = join(work, "guest-rtl-security-data.c");
  const security = readText(join(dll, "sec.c"));
  const sidFunctions = between(security, "NTSTATUS WINAPI RtlAllocateAndInitializeSid (",
    "\n/*\n *\tsecurity descriptor functions");
  const validateSid = between(sidFunctions, "BOOLEAN WINAPI RtlValidSid(", "\n}") + "\n}";
  if (!validateSid.includes("__EXCEPT_PAGE_FAULT"))
    throw Error("Unexpected Wine SID pointer validation");
  const selfRelativeField = between(security, "#define SELF_RELATIVE_FIELD", "\n");
  const descriptorFunctions = functions(join(dll, "sec.c"), [
    "RtlCreateSecurityDescriptor", "RtlValidSecurityDescriptor", "RtlLengthSecurityDescriptor",
    "RtlGetOwnerSecurityDescriptor", "RtlSetOwnerSecurityDescriptor",
    "RtlGetGroupSecurityDescriptor", "RtlSetGroupSecurityDescriptor",
    "RtlGetDaclSecurityDescriptor", "RtlSetDaclSecurityDescriptor",
    "RtlGetSaclSecurityDescriptor", "RtlSetSaclSecurityDescriptor",
    "RtlGetControlSecurityDescriptor", "RtlSetControlSecurityDescriptor",
  ]);
  const aclFunctions = between(security,"static NTSTATUS add_access_ace(","\n}") + "\n}\n" +
    between(security,"static size_t acl_bytesInUse(","\n}") + "\n}\n" +
    functions(join(dll,"sec.c"), [
    "RtlQueryInformationAcl", "RtlAddAccessDeniedAceEx", "RtlAddAuditAccessAceEx",
    "RtlAddAce", "RtlGetAce", "RtlDeleteAce",
    "RtlCreateAcl", "RtlFirstFreeAce", "RtlAddAccessAllowedAceEx", "RtlAddAccessAllowedAce",
    "RtlAddMandatoryAce",
  ]).replace("if (dwAceIndex >= pAcl->AceCount)",
      "if (!RtlValidAcl(pAcl) || dwAceIndex >= pAcl->AceCount)")
    .replace("    switch (dwAclInformationClass)", "    if (!RtlValidAcl(pAcl)) return STATUS_INVALID_ACL;\n    switch (dwAclInformationClass)")
    // Wine's RtlAddAce appends unconditionally. Validate and walk the
    // supplied ACE list before making room at the requested index.
    .replace("\tnrofaces=0;ace=acestart;", `    if (rev < MIN_ACL_REVISION || rev > MAX_ACL_REVISION) return STATUS_REVISION_MISMATCH;
    if (acelen > acl->AclSize || !guestCanRead((ULONG_PTR)acestart, acelen)) return STATUS_INVALID_PARAMETER;
    nrofaces=0;ace=acestart;`)
    .replace("\t\tnrofaces++;",`        DWORD left=acelen-((BYTE *)ace-(BYTE *)acestart);
        if (left<sizeof(*ace) || ace->AceSize<sizeof(*ace) || ace->AceSize>left) return STATUS_INVALID_PARAMETER;
        nrofaces++;`)
    .replace("\tmemcpy(targetace,acestart,acelen);",`    if (xnrofaces < acl->AceCount) {
        PACE_HEADER pos=(PACE_HEADER)(acl+1);
        while (xnrofaces--) pos=(PACE_HEADER)((BYTE *)pos+pos->AceSize);
        memmove((BYTE *)pos+acelen,pos,(BYTE *)targetace-(BYTE *)pos);
        targetace=pos;
    }
    memmove(targetace,acestart,acelen);`);
  // Wine tests the SID header under native SEH. Probe the same bytes first
  // in the guest; this checks shape, not token membership or SID authority.
  writeFileSync(guestSecurityData,
    security.slice(0, indexOf(security, "#include")) +
    '#include <string.h>\n#include "ntstatus.h"\n#include "winbase.h"\n#include "ddk/ntddk.h"\n' +
    'WINE_DEFAULT_DEBUG_CHANNEL(ntdll);\n' +
    'extern BOOL guestCanRead(ULONG_PTR, SIZE_T);\n' +
    sidFunctions.replace(validateSid, `
BOOLEAN WINAPI RtlValidSid(PSID sid)
{
    return sid && guestCanRead((ULONG_PTR)sid, FIELD_OFFSET(SID, IdentifierAuthority)) &&
           ((SID *)sid)->Revision == SID_REVISION &&
           ((SID *)sid)->SubAuthorityCount <= SID_MAX_SUB_AUTHORITIES;
}
`) + "\n" + selfRelativeField + "\n" + descriptorFunctions + `
/* Replace Wine's __TRY around the ACL walk with checked guest reads.
 * Reject truncated and non-advancing entries before appending an ACE. */
BOOLEAN WINAPI RtlValidAcl(PACL acl)
{
    if (!acl || !guestCanRead((ULONG_PTR)acl,sizeof(*acl)) ||
        acl->AclRevision<MIN_ACL_REVISION || acl->AclRevision>MAX_ACL_REVISION ||
        acl->AclSize<sizeof(*acl)) return FALSE;
    ULONG offset=sizeof(*acl);
    for (ULONG i=0;i<acl->AceCount;i++) {
        const ACE_HEADER *ace=(const ACE_HEADER *)((const BYTE *)acl+offset);
        if (acl->AclSize-offset<sizeof(*ace) || !guestCanRead((ULONG_PTR)ace,sizeof(*ace)) ||
            ace->AceSize<sizeof(*ace) || ace->AceSize>acl->AclSize-offset) return FALSE;
        offset+=ace->AceSize;
    }
    return TRUE;
}
` + aclFunctions);
  // Wine's CONTEXT_EX APIs manipulate caller-owned records. Guest CPU
  // features come from the existing read-only shared page, never the host.
  const exception = readText(join(dll, "exception.c"));
  const contextData = join(work, "guest-context-data.c");
  const context = exception.slice(indexOf(exception, "struct context_copy_range\n"));
  const earlyShift = "    UINT64 feature_mask = (ULONG64)1 << feature_id;";
  const featureCheck = "    if (feature_id < 2 || feature_id >= 64)\n        return NULL;";
  if (context.split(earlyShift).length !== 2 || context.split(featureCheck).length !== 2)
    throw Error("Unexpected Wine XSTATE feature check");
  writeFileSync(join(work,"wine-context-data.inc"),
    context.replace(earlyShift, "    UINT64 feature_mask;")
      .replace(featureCheck, featureCheck + "\n    feature_mask = (ULONG64)1 << feature_id;"));
  writeFileSync(contextData,
    exception.slice(0, indexOf(exception, "#include")) +
    '#include <string.h>\n#include "ntstatus.h"\n#include "windef.h"\n#include "winternl.h"\n#include "ddk/wdm.h"\n' +
    '#include "../../process/layout.h"\n' +
    'WINE_DEFAULT_DEBUG_CHANNEL(seh);\n' +
    '#define user_shared_data ((KUSER_SHARED_DATA *)EXECUTE_SHARED_USER_DATA)\n' +
    'C_ASSERT(sizeof(AMD64_CONTEXT) == 0x4d0);\nC_ASSERT(sizeof(CONTEXT_EX) == 0x20);\n' +
    '#include "wine-context-data.inc"\n');
  const heap = join(work, "guest-heap.c");
  const heapText = readText(join(dll, "heap.c"));
  // Caller-provided mappings can contain old data and survive MEM_RELEASE.
  // Start with fresh metadata and invalidate the handle before Wine frees it.
  const initHeap = "    heap->ffeeffee      = 0xffeeffee;";
  const freeHeap = "    addr = heap;\n    NtFreeVirtualMemory(";
  indexOf(heapText, initHeap);
  indexOf(heapText, freeHeap);
  const heapSource = heapText
    .replace(initHeap, "    if (addr) memset(heap, 0, sizeof(*heap));\n" + initHeap)
    .replace(freeHeap, "    heap->magic = 0;\n" + freeHeap);
  const destroyStart = indexOf(heapSource, "HANDLE WINAPI RtlDestroyHeap(");
  const destroyCheck = indexOf(heapSource, "    if (!(heap = unsafe_heap_from_handle(", destroyStart);
  const destroyChecked = indexOf(heapSource, "    if (!heap) return handle;", destroyCheck);
  const queryStart = indexOf(heapSource, "NTSTATUS WINAPI RtlQueryHeapInformation(");
  const querySwitch = indexOf(heapSource, "    switch (info_class)", queryStart);
  const setStart = indexOf(heapSource,"NTSTATUS WINAPI RtlSetHeapInformation(",querySwitch);
  const setEnd = indexOf(heapSource,"\n}",setStart);
  const heapSetting = heapSource.slice(setStart,setEnd);
  const unsupportedHeapOption = 'FIXME( "HEAP_INFORMATION_CLASS %u not implemented!\\n", info_class );\n        return STATUS_SUCCESS;';
  indexOf(heapSetting,unsupportedHeapOption);
  const validateHeapSetting = "        if (!(heap = unsafe_heap_from_handle( handle, 0, &flags ))) return STATUS_INVALID_HANDLE;";
  indexOf(heapSetting,validateHeapSetting);
  writeFileSync(heap, heapSource.slice(0, destroyCheck) +
    /* The guest has no native debugger; its PE exception path is outside this Wasm unit. */
    "    heap = unsafe_heap_from_handle( handle, 0, &heap_flags );\n" +
    heapSource.slice(destroyChecked, queryStart) +
    '#include "heap-compact-provider.h"\n' + heapSource.slice(queryStart, querySwitch) +
    "    if (info_class == EXECUTE_HEAP_COMPACT_CLASS) return execute_compact_query(handle, info, size_in, size_out);\n" +
    heapSource.slice(querySwitch,setStart) +
    "extern BOOL guestCanRead(ULONG_PTR,SIZE_T);\n" +
    heapSetting.replace(unsupportedHeapOption,unsupportedHeapOption.replace("STATUS_SUCCESS","STATUS_NOT_SUPPORTED"))
      .replace(validateHeapSetting,
        "        if (!guestCanRead((ULONG_PTR)handle, FIELD_OFFSET(struct heap, magic) + sizeof(DWORD))) return STATUS_INVALID_HANDLE;\n"+
        validateHeapSetting) +
    heapSource.slice(setEnd) +
    "\nHANDLE ExecuteDestroyGuestHeap(HANDLE handle)\n{\n" +
    "    if (!handle || handle == process_heap || !guestCanRead((ULONG_PTR)handle, sizeof(struct heap))) return handle;\n" +
    "    return RtlDestroyHeap(handle);\n}\n");
  const environment = join(work, "env.c");
  writeFileSync(environment, countedEnvironment(readText(join(dll, "env.c"))));
  const units = ["error.c", "rtl.c", "process.c"];
  for (const source of [
    heap,
    environment,
    ...units.map((name) => join(dll, name)),
    rtlStrings,
    guestSecurityData,
    unwindLookup,
    contextData,
    bitmap,
    locale,
    calendar,
    integers,
    actctx,
    resource,
    printfUnit,
    strings,
    console,
    procApi,
    unit,
    join(here, "runtime-platform.c"),
  ]) {
    const obj = join(work, parse(source).name + ".o");
    runCommand([
      ...flags,
      "-DNDEBUG",
      "-fPIC",
      "-mno-simd128",
      "-mno-bulk-memory",
      "-mno-bulk-memory-opt",
      "-include",
      join(here, "guest-imports.h"),
      "-I",
      dll,
      "-I",
      crt,
      "-I",
      kb,
      "-I",
      work,
      "-I",
      here,
      "-I",
      join(dirname(dirname(dll)), "libs/zlib"),
      "-c",
      source,
      "-o",
      obj,
    ]);
    objs.push(obj);
  }
  runCommand([
    flags[0],
    "wasm-ld",
    "-mwasm64",
    "--experimental-pic",
    "-shared",
    "--allow-undefined",
    "--no-entry",
    "--gc-sections",
    "--strip-debug",
    ...exports.map((sym) => "--export=" + sym),
    ...objs,
    "-o",
    join(work, "wine.wasm"),
  ]);
  // BSS includes Wine's address-wait queues and must fit below the main stack guard too.
  const sections = outputOf(["wasm-objdump", "-x", join(work, "wine.wasm")]);
  const footprint = /mem_size\s*:\s*(\d+)/.exec(sections);
  if (!footprint || Number(footprint[1]) > wineDataSize) {
    throw new Error("Wine data and BSS exceed the startup reservation");
  }
  let wat = outputOf([
    "wasm2wat",
    "--enable-threads",
    "--enable-memory64",
    "--enable-extended-const",
    "--generate-names",
    join(work, "wine.wasm"),
  ]);
  wat = guestMemory(wat);
  writeFileSync(join(work, "wine.wat"), wat);
  runCommand([
    "wat2wasm",
    "--enable-threads",
    "--enable-memory64",
    join(work, "wine.wat"),
    "-o",
    join(work, "wine.wasm"),
  ]);
}
function guestMemory(wat) {
  // wasm2wat's flat instruction form makes the effective address and access width explicit.
  // Position-independent code keeps pointers (including stack and static data) in guest VA space.
  const helpers = {};
  const lines = [];
  const memop = /^(i32|i64)\.(load|store)(8|16|32)?(_s|_u)?(?: offset=(\d+))?(?: align=\d+)?(\)?)$/;
  for (const line of wat.trimEnd().split("\n")) {
    const op = line.trim();
    if (op.startsWith("loop ")) {
      lines.push(line, "    call $pollWine");
      continue;
    }
    const atomic =
      /^(?:(i32|i64)\.atomic\.(load|store|rmw)(8|16|32)?(?:\.(\w+?))?(_u)?(?: offset=(\d+))?(\)?))$/.exec(op);
    if (atomic) {
      const [typ, action, narrow, rmw, , offset, close] = atomic.slice(1);
      const count = action === "load" ? 0 : rmw === "cmpxchg" ? 2 : 1;
      const suffix = op.split(" ")[0].replace(/\)+$/, "");
      const fn = "checked_" + suffix.replaceAll(".", "_");
      const params = Array.from({ length: count }, (_, i) => ` (param $v${i} ${typ})`).join("");
      const ret = action === "store" ? "" : ` (result ${typ})`;
      const rights = { load: 1, store: 2, rmw: 3 }[action];
      const width = Math.floor(Number(narrow || typ.slice(1)) / 8);
      const args = Array.from({ length: count }, (_, i) => `local.get $v${i}`).join(" ");
      helpers[fn] =
        `(func $${fn} (param $addr i64)${params} (param $off i64)${ret} (local $host i64) local.get $addr local.get $off i64.const ${width} i32.const ${rights} call $span local.tee $host local.get $host call $lockAtomic ${args} ${suffix} local.get $host call $unlockAtomic)`;
      lines.push(`    i64.const ${offset || 0}`, `    call $${fn}${close}`);
      continue;
    }
    const m = memop.exec(op);
    if (op === "memory.fill") {
      lines.push("    call $memset", "    drop");
      continue;
    }
    if (!m) {
      if (/^(?:[\w.]+\.(?:load|store|atomic)|memory\.|data\.drop)/.exec(op)) {
        throw new Error(`Unsupported guest memory instruction: ${op}`);
      }
      lines.push(line);
      continue;
    }
    const [typ, action, narrow, sign, offset, close] = m.slice(1);
    const suffix = action + (narrow || "") + (sign || "");
    const fn = `checked_${typ}_${suffix}`;
    const width = Math.floor(Number(narrow || typ.slice(1)) / 8);
    const write = action === "store";
    let params = "(param $addr i64) (param $off i64)";
    if (write) {
      params = `(param $addr i64) (param $value ${typ}) (param $off i64)`;
    } else {
      params += ` (result ${typ})`;
    }
    let direct =
      `local.get $addr local.get $off i64.const ${width} i32.const ${write ? 2 : 1} call $span ` +
      (write ? "local.get $value " : "") +
      `${typ}.${suffix}`;
    if (width > 1) {
      const args = `local.get $addr local.get $off i32.const ${width}`;
      let slow;
      if (write) {
        slow = args + " local.get $value " + (typ === "i32" ? "i64.extend_i32_u " : "") + "call $scatter";
      } else {
        slow = args + " call $gather" + (typ === "i32" ? " i32.wrap_i64" : "");
        if (sign === "_s") {
          slow += ` ${typ}.extend${width * 8}_s`;
        }
      }
      const result = write ? "" : ` (result ${typ})`;
      direct = `local.get $addr local.get $off i64.add i64.const 4095 i64.and i64.const ${4096 - width} i64.gt_u if${result} ${slow} else ${direct} end`;
    }
    helpers[fn] = `(func $${fn} ${params} ${direct})`;
    lines.push(`    i64.const ${offset || 0}`, `    call $${fn}${close}`);
  }
  wat = lines.join("\n").trimEnd();
  // Replace the PIC loader imports with per-instance globals and passive data initialization.
  wat = wat.replace(/  \(import "env" "__(?:memory_base|table_base|stack_pointer)" \(global .*?\)\)\n/g, "");
  // No native Wasm callbacks are registered for guest DLL notifications.
  wat = wat.replaceAll(
    '(import "env" "__indirect_function_table" (table $env.__indirect_function_table i64 0 funcref))',
    "",
  );
  const allowed = [
    "guestCas128",
    "guestCanRead",
    "executeUnwindGuestRange",
    "NtAlertThreadByThreadId",
    "NtAlertMultipleThreadByThreadId",
    "NtWaitForAlertByThreadId",
    "memory",
    "NtAllocateVirtualMemory",
    "NtFreeVirtualMemory",
    "NtCurrentTeb",
    "memset",
    "memcpy",
    "enter_dll",
    "enter_delay_hook",
    "system_information_gate",
    "csr_connect_gate",
    "heap_service_gate",
    "module_query_gate",
    "dynamic_tls_gate",
    "dll_handle_gate",
    "ldr_proc_gate",
    "ldr_load_gate",
    "fls_service_gate",
    "enter_fls_callback",
    "NtProtectVirtualMemory",
    "map_library",
    "known_system_import",
    "wow64_module_path",
    "release_mapped_image",
    "guest_console_write",
    "new_guest_thread",
    "process_call",
    "validate_guest_process_token",
    "end_process",
    "end_thread",
    "loadWineNormalization",
    "discardWineNormalization",
  ];
  const missing = Array.from(wat.matchAll(/\(import "env" "([^"]+)"/g), (m) => m[1])
    .filter((name) => !allowed.includes(name));
  if (missing.length) throw new Error(`Missing Wine runtime dependencies: ${missing.join(", ")}`);
  wat = wat.replaceAll('(import "env" "end_thread"', '(import "browser" "endThread"');
  wat = wat.replaceAll('(import "env" "end_process"', '(import "browser" "endProcess"');
  wat = wat.replaceAll('(import "env" "map_library"', '(import "browser" "mapLibrary"');
  wat = wat.replaceAll('(import "env" "wow64_module_path"', '(import "browser" "wow64ModulePath"');
  wat = wat.replaceAll('(import "env" "known_system_import"', '(import "browser" "knownSystemImport"');
  wat = wat.replaceAll('(import "env"', '(import "core"');
  const firstFunc = indexOf(wat, "  (import ");
  wat =
    wat.slice(0, firstFunc) +
    '  (import "core" "guestSpan" (func $span (param i64 i64 i64 i32) (result i64)))\n' +
    wat.slice(firstFunc);
  wat =
    wat.slice(0, firstFunc) +
    '  (import "core" "gather" (func $gather (param i64 i64 i32) (result i64)))\n  (import "core" "scatter" (func $scatter (param i64 i64 i32 i64)))\n' +
    wat.slice(firstFunc);
  for (const name of ["lockAtomic", "unlockAtomic", "pollWine"]) {
    wat =
      wat.slice(0, firstFunc) +
      `  (import "core" "${name}" (func $${name}${name==="pollWine" ? "" : " (param i64)"}))
` +
      wat.slice(firstFunc);
  }
  const init = [];
  const dataCount = (wat.match(/^  \(data /gm) ?? []).length;
  function segment(_, name, rawOffset, data) {
    const size = (data.match(/\\(?:[0-9a-fA-F]{2}|.)|[^\\]/g) ?? []).length;
    const offset = Number(rawOffset || 0);
    if (offset + size > wineDataSize) {
      throw new Error("Wine static data exceeds startup reservation");
    }
    init.push(
      `local.get $base i64.const ${offset} i64.const ${size} i32.const 2 call $span i32.const 0 i32.const ${size} memory.init ${name} data.drop ${name}`,
    );
    return `  (data ${name} "${data}")`;
  }
  wat = wat.replace(
    /  \(data (\$[^ ]+) \(global.get \$__memory_base(?:\s+i64.const (\d+)\s+i64.add)?\) "((?:\\.|[^"\\])*)"\)/g,
    segment,
  );
  if (!init.length || init.length !== dataCount || !wat.endsWith(")")) {
    throw new Error("Unexpected PIC heap layout");
  }
  return (
    wat.slice(0, -1) +
    `
  (table $env.__indirect_function_table i64 0 0 funcref)
  (global $__stack_pointer (export "wineStackPointer") (mut i64) (i64.const 0))
  (global $__memory_base (export "wineDataBase") (mut i64) (i64.const 0))
  (global $__table_base i64 (i64.const 0))
  (func (export "prepareWine") (param $base i64) (param $top i64)
    local.get $base global.set $__memory_base
    local.get $top global.set $__stack_pointer
` +
    init.join("\n") +
    "\n    call $__wasm_apply_data_relocs)\n" +
    Object.values(helpers).join("\n") +
    "\n)"
  );
}
