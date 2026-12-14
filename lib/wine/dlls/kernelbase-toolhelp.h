/* The compact loader publishes the calling process's load order. Copy
 * both names under the loader lock before Wine packs the module records. */
static BOOL fetch_module(DWORD process,DWORD flags,LDR_DATA_TABLE_ENTRY **modules,ULONG *count)
{
    PEB *peb=RtlGetCurrentPeb();
    LIST_ENTRY *head=&peb->LdrData->InLoadOrderModuleList;
    ULONG length=0;
    NTSTATUS status=STATUS_SUCCESS;

    *count=0;
    if (!(flags & TH32CS_SNAPMODULE)) return TRUE;
    if (process && process!=GetCurrentProcessId()) {
        SetLastError(ERROR_PARTIAL_COPY);
        return FALSE;
    }
    RtlEnterCriticalSection(peb->LoaderLock);
    for (LIST_ENTRY *item=head->Flink;item!=head;item=item->Flink) ++length;
    *modules=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,length*sizeof(**modules));
    if (!*modules) status=STATUS_NO_MEMORY;
    for (LIST_ENTRY *item=head->Flink;!status && item!=head;item=item->Flink) {
        const LDR_DATA_TABLE_ENTRY *source=CONTAINING_RECORD(item,LDR_DATA_TABLE_ENTRY,InLoadOrderLinks);
        LDR_DATA_TABLE_ENTRY *entry=&(*modules)[(*count)++];
        entry->DllBase=source->DllBase;
        entry->SizeOfImage=source->SizeOfImage;
        status=RtlDuplicateUnicodeString(0,&source->BaseDllName,&entry->BaseDllName);
        if (!status) status=RtlDuplicateUnicodeString(0,&source->FullDllName,&entry->FullDllName);
    }
    RtlLeaveCriticalSection(peb->LoaderLock);
    if (status) SetLastError(RtlNtStatusToDosError(status));
    return !status;
}
