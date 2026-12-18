/* For a WOW64 caller the native PEB describes the carrier DLLs. Capture
 * the PE32 loader's list instead, then let Wine pack the same snapshot. */
DWORD Wow64Module(DWORD,DWORD,DWORD,DWORD);
struct toolhelp_module32 {
    DWORD base,size;
    WCHAR name[MAX_MODULE_NAME32+1],path[MAX_PATH];
};
C_ASSERT(sizeof(struct toolhelp_module32)==1040);

static BOOL fetch_modules32(LDR_DATA_TABLE_ENTRY **modules,ULONG *count)
{
    ULONG capacity=Wow64Module(WOW_MODULE_SNAPSHOT,0,0,0);
    struct toolhelp_module32 *rows;
    DWORD error=ERROR_NOT_ENOUGH_MEMORY;
    if (!capacity) return TRUE;
    if (capacity>MAXDWORD/sizeof(*rows) ||
        !(rows=HeapAlloc(GetProcessHeap(),0,capacity*sizeof(*rows)))) {
        SetLastError(error);
        return FALSE;
    }
    if ((ULONG_PTR)rows<=MAXDWORD) {
        ULONG length=Wow64Module(WOW_MODULE_SNAPSHOT,0,PtrToUlong(rows),capacity);
        if (length>capacity) error=ERROR_BAD_LENGTH;
        else if ((*modules=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,length*sizeof(**modules)))) {
            error=0;
            for (ULONG i=0;i<length;i++) {
                LDR_DATA_TABLE_ENTRY *entry=&(*modules)[(*count)++];
                UNICODE_STRING name;
                NTSTATUS status;
                entry->DllBase=ULongToPtr(rows[i].base);
                entry->SizeOfImage=rows[i].size;
                RtlInitUnicodeString(&name,rows[i].name);
                status=RtlDuplicateUnicodeString(0,&name,&entry->BaseDllName);
                RtlInitUnicodeString(&name,rows[i].path);
                if (!status) status=RtlDuplicateUnicodeString(0,&name,&entry->FullDllName);
                if (status) { error=RtlNtStatusToDosError(status); break; }
            }
        }
    }
    HeapFree(GetProcessHeap(),0,rows);
    if (error) SetLastError(error);
    return !error;
}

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
    BOOL wow64;
    if (!IsWow64Process(GetCurrentProcess(),&wow64)) return FALSE;
    if (wow64) return fetch_modules32(modules,count);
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

/* Store the heap IDs in the same mapping as Wine's process, thread and
 * module snapshots. Only the calling guest has access to its heap manager. */
struct toolhelp_heaps {
    HANDLE local[32], *ids;
    ULONG count;
};

static BOOL fetch_heaps(DWORD process,DWORD flags,struct toolhelp_heaps *heaps)
{
    ULONG capacity=ARRAY_SIZE(heaps->local);
    heaps->ids=heaps->local;
    heaps->count=0;
    if (!(flags & TH32CS_SNAPHEAPLIST)) return TRUE;
    if (process && process!=GetCurrentProcessId()) {
        SetLastError(ERROR_PARTIAL_COPY);
        return FALSE;
    }
    for (;;) {
        ULONG count=RtlGetProcessHeaps(capacity,heaps->ids);
        if (count<=capacity) {
            heaps->count=count;
            return TRUE;
        }
        if (heaps->ids!=heaps->local) HeapFree(GetProcessHeap(),0,heaps->ids);
        if (count>MAXLONG/sizeof(HANDLE) ||
            !(heaps->ids=HeapAlloc(GetProcessHeap(),0,count*sizeof(HANDLE)))) {
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return FALSE;
        }
        capacity=count;
    }
}

static void free_heaps(struct toolhelp_heaps *heaps)
{
    if (heaps->ids!=heaps->local) HeapFree(GetProcessHeap(),0,heaps->ids);
}

static DWORD fill_heaps(struct snapshot *snap,const struct toolhelp_heaps *heaps)
{
    DWORD bytes=heaps->count*sizeof(HANDLE);
    snap->heap_pid=GetCurrentProcessId();
    snap->heap_count=heaps->count;
    snap->heap_pos=0;
    memcpy(snap->data,heaps->ids,bytes);
    return bytes;
}

static BOOL next_heap_list(HANDLE handle,HEAPLIST32 *entry,BOOL first)
{
    if (!entry || entry->dwSize<sizeof(*entry)) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    struct snapshot *snap=MapViewOfFile(handle,FILE_MAP_ALL_ACCESS,0,0,0);
    if (!snap) return FALSE;

    MEMORY_BASIC_INFORMATION info;
    DWORD error=ERROR_NO_MORE_FILES;
    ULONG pos=first ? 0 : snap->heap_pos;
    if (pos<snap->heap_count) {
        if (!VirtualQuery(snap,&info,sizeof(info)) ||
            offsetof(struct snapshot,data)+(pos+1ull)*sizeof(HANDLE)>info.RegionSize)
            error=ERROR_INVALID_DATA;
        else {
            /* RtlGetProcessHeaps always puts the default heap first. */
            *entry=(HEAPLIST32){sizeof(*entry),snap->heap_pid,((ULONG_PTR *)snap->data)[pos],
                                 pos ? 0 : HF32_DEFAULT};
            snap->heap_pos=pos+1;
            error=0;
        }
    }
    UnmapViewOfFile(snap);
    if (error) SetLastError(error);
    return !error;
}

BOOL WINAPI Heap32ListFirst(HANDLE handle,HEAPLIST32 *entry)
{
    return next_heap_list(handle,entry,TRUE);
}

BOOL WINAPI Heap32ListNext(HANDLE handle,HEAPLIST32 *entry)
{
    return next_heap_list(handle,entry,FALSE);
}

/* Wine's tlhelp32.h omits the block type constants. */
#ifndef LF32_FIXED
#define LF32_FIXED 1
#define LF32_FREE 2
#endif

static BOOL next_heap_entry(HEAPENTRY32 *entry,DWORD process,ULONG_PTR id,BOOL first)
{
    struct toolhelp_heaps heaps;
    HANDLE heap;
    PROCESS_HEAP_ENTRY block={0};
    DWORD error=ERROR_NO_MORE_FILES;
    ULONG i;
    if (!entry || entry->dwSize<sizeof(*entry)) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    if (!first) {
        process=entry->th32ProcessID;
        id=entry->th32HeapID;
    }
    heap=(HANDLE)id;
    if (!fetch_heaps(process,TH32CS_SNAPHEAPLIST,&heaps)) return FALSE;
    for (i=0;i<heaps.count;i++) if (heaps.ids[i]==heap) break;
    free_heaps(&heaps);
    if (i<heaps.count && RtlLockHeap(heap)) {
        /* A Toolhelp cursor may have gone stale between calls. Locate the
         * prior block in the live walk before advancing, without treating
         * caller-provided addresses as pointers to heap metadata. */
        BOOL ready=first;
        while (HeapWalk(heap,&block)) {
            if (block.wFlags & (PROCESS_HEAP_REGION|PROCESS_HEAP_UNCOMMITTED_RANGE)) continue;
            DWORD flags=block.wFlags & PROCESS_HEAP_ENTRY_BUSY ? LF32_FIXED : LF32_FREE;
            if (!ready) {
                if ((ULONG_PTR)block.lpData!=entry->dwAddress) continue;
                if (entry->dwBlockSize!=block.cbData || entry->dwFlags!=flags) break;
                ready=TRUE;
                continue;
            }
            *entry=(HEAPENTRY32){sizeof(*entry),flags==LF32_FIXED ? block.lpData : NULL,
                                 (ULONG_PTR)block.lpData,block.cbData,flags,0,0,GetCurrentProcessId(),id};
            error=0;
            break;
        }
        if (error && (!ready || GetLastError()!=ERROR_NO_MORE_ITEMS)) error=ERROR_INVALID_DATA;
        RtlUnlockHeap(heap);
    }
    if (error) SetLastError(error);
    return !error;
}

BOOL WINAPI Heap32First(HEAPENTRY32 *entry,DWORD process,ULONG_PTR id)
{
    return next_heap_entry(entry,process,id,TRUE);
}

BOOL WINAPI Heap32Next(HEAPENTRY32 *entry)
{
    return next_heap_entry(entry,0,0,FALSE);
}
