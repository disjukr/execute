/* SPDX-License-Identifier: MIT
 * Keep Wine's snapshot section, enumeration cursors and last errors. Only
 * the pointer-sized fields of the public Toolhelp records change width. */
#include <tlhelp32.h>

struct process_entry32 {
    DWORD size,usage,pid,heap,module,threads,parent;
    LONG priority;
    DWORD flags;
    BYTE name[];
};
struct module_entry32 {
    DWORD size,id,pid,global,local,base,length,module;
    BYTE names[];
};
struct heap_list32 { DWORD size,pid,heap,flags; };
struct heap_entry32 { DWORD size,handle,address,length,flags,locks,reserved,pid,heap; };

static BOOL toolhelp_size(const DWORD *size,DWORD needed)
{
    if (size && *size>=needed) return TRUE;
    SetLastError(ERROR_INSUFFICIENT_BUFFER);
    return FALSE;
}

static void toolhelp_name(BYTE *dest,const WCHAR *src,DWORD count,BOOL wide)
{
    if (!wide) {
        if (!WideCharToMultiByte(CP_ACP,0,src,-1,(char *)dest,count,NULL,NULL)) *dest=0;
        return;
    }
    WCHAR *out=(WCHAR *)dest;
    while (--count && *src) *out++=*src++;
    *out=0;
}

S(CreateToolhelp32Snapshot) { return HandleToLong(CreateToolhelp32Snapshot(a[0],a[1])); }
S(Thread32First) { return toolhelp_size(P(1),sizeof(THREADENTRY32)) && Thread32First(H(0),P(1)); }
S(Thread32Next) { return toolhelp_size(P(1),sizeof(THREADENTRY32)) && Thread32Next(H(0),P(1)); }

static BOOL process_entry(UINT *a,BOOL first,BOOL wide)
{
    struct process_entry32 *out=P(1);
    DWORD size=sizeof(*out)+MAX_PATH*(wide ? sizeof(WCHAR) : 1);
    PROCESSENTRY32W entry;
    if (!toolhelp_size(P(1),size)) return FALSE;
    entry.dwSize=sizeof(entry);
    if (!(first ? Process32FirstW(H(0),&entry) : Process32NextW(H(0),&entry))) return FALSE;
    out->size=size;
    out->usage=entry.cntUsage;
    out->pid=entry.th32ProcessID;
    out->heap=entry.th32DefaultHeapID;
    out->module=entry.th32ModuleID;
    out->threads=entry.cntThreads;
    out->parent=entry.th32ParentProcessID;
    out->priority=entry.pcPriClassBase;
    out->flags=entry.dwFlags;
    toolhelp_name(out->name,entry.szExeFile,MAX_PATH,wide);
    return TRUE;
}
S(Process32First) { return process_entry(a,TRUE,FALSE); }
S(Process32Next) { return process_entry(a,FALSE,FALSE); }
S(Process32FirstW) { return process_entry(a,TRUE,TRUE); }
S(Process32NextW) { return process_entry(a,FALSE,TRUE); }

static BOOL module_entry(UINT *a,BOOL first,BOOL wide)
{
    struct module_entry32 *out=P(1);
    DWORD unit=wide ? sizeof(WCHAR) : 1;
    DWORD size=sizeof(*out)+(MAX_MODULE_NAME32+1+MAX_PATH)*unit;
    MODULEENTRY32W entry;
    if (!toolhelp_size(P(1),size)) return FALSE;
    entry.dwSize=sizeof(entry);
    if (!(first ? Module32FirstW(H(0),&entry) : Module32NextW(H(0),&entry))) return FALSE;
    out->size=size;
    out->id=entry.th32ModuleID;
    out->pid=entry.th32ProcessID;
    out->global=entry.GlblcntUsage;
    out->local=entry.ProccntUsage;
    out->base=PtrToUlong(entry.modBaseAddr);
    out->length=entry.modBaseSize;
    out->module=PtrToUlong(entry.hModule);
    toolhelp_name(out->names,entry.szModule,MAX_MODULE_NAME32+1,wide);
    toolhelp_name(out->names+(MAX_MODULE_NAME32+1)*unit,entry.szExePath,MAX_PATH,wide);
    return TRUE;
}
S(Module32First) { return module_entry(a,TRUE,FALSE); }
S(Module32Next) { return module_entry(a,FALSE,FALSE); }
S(Module32FirstW) { return module_entry(a,TRUE,TRUE); }
S(Module32NextW) { return module_entry(a,FALSE,TRUE); }

static BOOL heap_list(UINT *a,BOOL first)
{
    struct heap_list32 *out=P(1);
    HEAPLIST32 entry;
    if (!toolhelp_size(P(1),sizeof(*out))) return FALSE;
    entry.dwSize=sizeof(entry);
    if (!(first ? Heap32ListFirst(H(0),&entry) : Heap32ListNext(H(0),&entry))) return FALSE;
    *out=(struct heap_list32){sizeof(*out),entry.th32ProcessID,entry.th32HeapID,entry.dwFlags};
    return TRUE;
}
S(Heap32ListFirst) { return heap_list(a,TRUE); }
S(Heap32ListNext) { return heap_list(a,FALSE); }

static BOOL heap_entry(UINT *a,BOOL first)
{
    struct heap_entry32 *out=P(0);
    HEAPENTRY32 entry;
    if (!toolhelp_size(P(0),sizeof(*out))) return FALSE;
    entry.dwSize=sizeof(entry);
    if (first) {
        if (!Heap32First(&entry,a[1],a[2])) return FALSE;
    } else {
        entry.hHandle=ULongToHandle(out->handle);
        entry.dwAddress=out->address;
        entry.dwBlockSize=out->length;
        entry.dwFlags=out->flags;
        entry.dwLockCount=out->locks;
        entry.dwResvd=out->reserved;
        entry.th32ProcessID=out->pid;
        entry.th32HeapID=out->heap;
        if (!Heap32Next(&entry)) return FALSE;
    }
    *out=(struct heap_entry32){sizeof(*out),HandleToULong(entry.hHandle),entry.dwAddress,
        entry.dwBlockSize,entry.dwFlags,entry.dwLockCount,entry.dwResvd,entry.th32ProcessID,entry.th32HeapID};
    return TRUE;
}
S(Heap32First) { return heap_entry(a,TRUE); }
S(Heap32Next) { return heap_entry(a,FALSE); }
