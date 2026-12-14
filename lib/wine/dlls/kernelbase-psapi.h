/* Wine kernelbase/debug.c's native module walk, restricted to the current
 * AMD64 guest. Keep the loader list stable while copying out addresses.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static BOOL local_module_process(HANDLE process)
{
    if (process==GetCurrentProcess()) return TRUE;
    DWORD id=GetProcessId(process);
    if (!id) return FALSE;
    if (id==GetCurrentProcessId()) return TRUE;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

/* Wine's module iterator reads another process's PEB. This guest can
 * inspect its own load order directly while holding the loader lock. */
static BOOL get_ldr_module(HANDLE process,HMODULE module,LDR_DATA_TABLE_ENTRY *result)
{
    if (!local_module_process(process)) return FALSE;
    PEB *peb=RtlGetCurrentPeb();
    LIST_ENTRY *head=&peb->LdrData->InLoadOrderModuleList;
    RtlEnterCriticalSection(peb->LoaderLock);
    for (LIST_ENTRY *item=head->Flink;item!=head;item=item->Flink) {
        LDR_DATA_TABLE_ENTRY *entry=CONTAINING_RECORD(item,LDR_DATA_TABLE_ENTRY,InLoadOrderLinks);
        if (module && module!=entry->DllBase) continue;
        result->DllBase=entry->DllBase;
        result->SizeOfImage=entry->SizeOfImage;
        result->EntryPoint=entry->EntryPoint;
        RtlLeaveCriticalSection(peb->LoaderLock);
        return TRUE;
    }
    RtlLeaveCriticalSection(peb->LoaderLock);
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

BOOL WINAPI K32EnumProcessModulesEx(HANDLE process,HMODULE *modules,DWORD bytes,
                                     DWORD *needed,DWORD filter)
{
    struct module_push mp={modules,bytes,0};
    if (filter & ~LIST_MODULES_ALL) return set_ntstatus(STATUS_INVALID_PARAMETER);
    if (!needed || (bytes && !modules)) return set_ntstatus(STATUS_ACCESS_VIOLATION);
    if (!local_module_process(process)) return FALSE;
    if (filter!=LIST_MODULES_32BIT) {
        PEB *peb=RtlGetCurrentPeb();
        LIST_ENTRY *head=&peb->LdrData->InLoadOrderModuleList;
        RtlEnterCriticalSection(peb->LoaderLock);
        for (LIST_ENTRY *item=head->Flink;item!=head;item=item->Flink) {
            LDR_DATA_TABLE_ENTRY *entry=CONTAINING_RECORD(item,LDR_DATA_TABLE_ENTRY,InLoadOrderLinks);
            module_push(&mp,entry->DllBase);
        }
        RtlLeaveCriticalSection(peb->LoaderLock);
    }
    *needed=mp.size;
    return TRUE;
}

DWORD WINAPI K32GetModuleBaseNameW(HANDLE process,HMODULE module,WCHAR *name,DWORD size)
{
    if (!name || !size) return set_ntstatus(STATUS_INVALID_PARAMETER);
    if (!local_module_process(process)) return 0;
    PEB *peb=RtlGetCurrentPeb();
    LIST_ENTRY *head=&peb->LdrData->InLoadOrderModuleList;
    RtlEnterCriticalSection(peb->LoaderLock);
    for (LIST_ENTRY *item=head->Flink;item!=head;item=item->Flink) {
        LDR_DATA_TABLE_ENTRY *entry=CONTAINING_RECORD(item,LDR_DATA_TABLE_ENTRY,InLoadOrderLinks);
        if (module && module!=entry->DllBase) continue;
        DWORD n=entry->BaseDllName.Length/sizeof(WCHAR);
        if (n>size) n=size;
        registry_copy(name,entry->BaseDllName.Buffer,n*sizeof(WCHAR));
        if (n<size) name[n]=0;
        RtlLeaveCriticalSection(peb->LoaderLock);
        return n;
    }
    RtlLeaveCriticalSection(peb->LoaderLock);
    SetLastError(ERROR_INVALID_HANDLE);
    return 0;
}
