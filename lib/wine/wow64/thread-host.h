/* The WoW64 CPU transfer expects TEB64.TlsSlots[1] to point at this
 * thread's CPU area. Only the PEB and the entry image are process-wide. */
static struct {
    DWORD reserved[2],image_base,padding[3],process_heap;
    BYTE tail[0x1d4-0x1c]; /* includes TlsBitmapBits and TlsExpansionBitmapBits */
} peb32;

/* The PEB for a WoW64 caller lives in the low host image, not at the
 * fixed offset from the native PEB assumed by Wine's Unix loader. */
_Static_assert(sizeof(PROCESS_BASIC_INFORMATION32)==24,"32-bit process information");
S(NtQueryInformationProcess)
{
    HANDLE process=LongToHandle((LONG)a[0]);
    ULONG kind=a[1],len=a[3],*returned=P(4);
    void *out=P(2);
    switch (kind) {
    case ProcessBasicInformation:
    case ProcessWow64Information: {
        ULONG size=kind==ProcessBasicInformation ? sizeof(PROCESS_BASIC_INFORMATION32) : sizeof(ULONG);
        if (len!=size) return STATUS_INFO_LENGTH_MISMATCH;
        if (!out) return STATUS_ACCESS_VIOLATION;
        PROCESS_BASIC_INFORMATION info;
        NTSTATUS status=NtQueryInformationProcess(process,ProcessBasicInformation,&info,sizeof(info),NULL);
        if (status) return status;
        DWORD peb=info.UniqueProcessId==GetCurrentProcessId() ? ptr32(&peb32) : 0;
        if (kind==ProcessBasicInformation) {
            /* Windows 11 WoW64 leaves the BasePriority slot untouched. */
            PROCESS_BASIC_INFORMATION32 *result=out;
            result->ExitStatus=info.ExitStatus;
            result->PebBaseAddress=peb;
            result->AffinityMask=(ULONG)info.AffinityMask;
            result->UniqueProcessId=(ULONG)info.UniqueProcessId;
            result->InheritedFromUniqueProcessId=(ULONG)info.InheritedFromUniqueProcessId;
        } else *(ULONG *)out=peb;
        if (returned) *returned=size;
        return STATUS_SUCCESS;
    }
    case ProcessImageFileName:
    case ProcessImageFileNameWin32:
    case 60: /* ProcessCommandLineInformation, absent from MinGW */
    {
        /* Wine wow64/process.c uses an inline UNICODE_STRING32 and adjusts
         * both buffer sizes for the wider native header. Bound the temporary
         * by the USHORT string length, even if the caller passes MAXDWORD. */
        struct { UNICODE_STRING str; WCHAR text[MAX_PATH]; } local;
        const ULONG delta=sizeof(UNICODE_STRING)-sizeof(UNICODE_STRING32);
        ULONG capacity=min(len,0x10000u+sizeof(UNICODE_STRING32))+delta,needed=0;
        UNICODE_STRING *str=&local.str;
        if (capacity>sizeof(local)) {
            str=HeapAlloc(GetProcessHeap(),0,capacity);
            if (!str) return (NTSTATUS)0xc0000017; /* STATUS_NO_MEMORY */
        }
        NTSTATUS status=NtQueryInformationProcess(process,kind,str,capacity,&needed);
        if (!status) {
            if (out) {
                UNICODE_STRING32 *result=out;
                result->Length=str->Length;
                result->MaximumLength=str->MaximumLength;
                result->Buffer=ptr32(result+1);
                __movsb((BYTE *)(result+1),(BYTE *)str->Buffer,str->MaximumLength);
            } else status=STATUS_ACCESS_VIOLATION;
        }
        if (str!=&local.str) HeapFree(GetProcessHeap(),0,str);
        if (returned && needed>=delta) *returned=needed-delta;
        return status;
    }
    case ProcessTimes:
    case ProcessExecuteFlags:
    case ProcessDefaultHardErrorMode:
    case ProcessSessionInformation:
    case ProcessWindowInformation:
        return NtQueryInformationProcess(process,kind,out,len,returned);
    default:
        return (NTSTATUS)0xc0000003; /* STATUS_INVALID_INFO_CLASS */
    }
}

struct thread32 {
    struct { DWORD flags; WOW64_CONTEXT context; } cpu;
    struct {
        NT_TIB32 tib;
        DWORD environment,pid,tid,rpc,tls,peb,last_error;
        BYTE reserved[0xc0-0x38];
        DWORD syscall;
        BYTE tail[0xe0c-0xc4];
        DWORD deallocation_stack;
        BYTE rest[0x1000-0xe10];
    } teb;
    struct locale_list *locales;
};
_Static_assert(offsetof(struct thread32,teb.syscall)-offsetof(struct thread32,teb)==0xc0,
               "TEB32.WOW32Reserved");
static SIZE_T default_stack;

/* The WOW64 CPU context occupies the first field of the allocation.
 * TLS slot 1 is reserved by the guest loader for this pointer. */
static struct thread32 **thread32_slot(void *teb)
{
    return (struct thread32 **)((BYTE *)teb+0x1488);
}


static struct thread32 *prepare_thread32(SIZE_T requested, DWORD flags, DWORD entry, DWORD proc, DWORD arg)
{
    SIZE_T stack_size=flags&STACK_SIZE_PARAM_IS_A_RESERVATION && requested
        ? requested : max(default_stack,requested);
    stack_size=(stack_size+4095)&~(SIZE_T)4095;
    SIZE_T data_size=(sizeof(struct thread32)+4095)&~(SIZE_T)4095;
    SIZE_T size=data_size+4096+stack_size;
    HANDLE self=GetCurrentProcess();
    void *allocation=NULL;
    NTSTATUS status=NtAllocateVirtualMemory(self,&allocation,user_limit,&size,MEM_RESERVE,PAGE_NOACCESS);
    if (status) goto fail;
    void *base=allocation;
    status=NtAllocateVirtualMemory(self,&base,0,&data_size,MEM_COMMIT,PAGE_READWRITE);
    if (status) goto fail;
    void *stack=(BYTE *)allocation+data_size+4096;
    status=NtAllocateVirtualMemory(self,&stack,0,&stack_size,MEM_COMMIT,PAGE_READWRITE);
    if (status) goto fail;
    struct thread32 *t=allocation;
    t->teb.tib.ExceptionList=UINT32_MAX;
    t->teb.tib.StackBase=ptr32((BYTE *)stack+stack_size);
    t->teb.tib.StackLimit=ptr32(stack);
    t->teb.deallocation_stack=ptr32((BYTE *)stack-4096);
    t->teb.tib.Self=ptr32(&t->teb);
    t->teb.peb=ptr32(&peb32);
    t->teb.pid=GetCurrentProcessId();
    t->teb.syscall=ptr32(bop);
    t->cpu.context.Eip=entry;
    t->cpu.context.SegCs=cs32_sel;
    t->cpu.context.SegSs=t->cpu.context.SegEs=t->cpu.context.SegDs=ss32_sel;
    t->cpu.context.SegFs=0x63;
    DWORD *sp=(DWORD *)((BYTE *)stack+stack_size)-(proc ? 5 : 1);
    if (proc) { sp[1]=proc; sp[2]=arg; }
    t->cpu.context.Esp=ptr32(sp);
    return t;
fail:
    if (allocation) VirtualFree(allocation,0,MEM_RELEASE);
    SetLastError(RtlNtStatusToDosError(status));
    return NULL;
}

static DWORD WINAPI enter_thread32(void *data)
{
    struct thread32 *t=data;
    t->teb.tid=GetCurrentThreadId();
    InitWowTeb(&t->teb,leaf32,&t->cpu.context);
    *thread32_slot(NtCurrentTeb())=t;
    BTCpuSimulate();
    return ERROR_BAD_EXE_FORMAT;
}

_Static_assert(sizeof(THREAD_BASIC_INFORMATION32)==28,"32-bit thread information");
_Static_assert(sizeof(WINE_THREAD_BASIC_INFORMATION)==48,"native thread information");
_Static_assert(sizeof(WOW64_CONTEXT)==0x2cc,"PE32 context");
S(NtGetContextThread)
{
    return NtQueryInformationThread(LongToHandle(a[0]),(THREADINFOCLASS)29,P(1),sizeof(WOW64_CONTEXT),NULL);
}
S(GetThreadContext)
{
    NTSTATUS status=svc_NtGetContextThread(a);
    if (status<0) SetLastError(RtlNtStatusToDosError(status));
    return status>=0;
}
/* Wine RtlWow64SetThreadContext uses the native ThreadWow64Context class. */
S(NtSetContextThread)
{
    return NtSetInformationThread(LongToHandle(a[0]),(THREADINFOCLASS)29,P(1),sizeof(WOW64_CONTEXT));
}
S(SetThreadContext)
{
    NTSTATUS status=svc_NtSetContextThread(a);
    if (status<0) SetLastError(RtlNtStatusToDosError(status));
    return status>=0;
}
S(NtQueryInformationThread)
{
    HANDLE thread=LongToHandle(a[0]);
    ULONG kind=a[1],len=a[3],*retlen=P(4);
    void *out=P(2);
    if (!out && len) return (NTSTATUS)0xc0000005;
    switch (kind) {
    case ThreadBasicInformation: {
        WINE_THREAD_BASIC_INFORMATION info;
        NTSTATUS status=NtQueryInformationThread(thread,kind,&info,sizeof(info),NULL);
        if (status) return status;
        THREAD_BASIC_INFORMATION32 info32={0};
        info32.ExitStatus=info.ExitStatus;
        /* The x86 stack and TEB live in the allocation referenced by
         * the target thread's WOW64 CPU slot. */
        if (info.TebBaseAddress && HandleToULong(info.ClientId.UniqueProcess)==GetCurrentProcessId()) {
            struct thread32 *t=*thread32_slot(info.TebBaseAddress);
            if (t) info32.TebBaseAddress=ptr32(&t->teb);
        }
        put_client_id(&info32.ClientId,&info.ClientId);
        info32.AffinityMask=(ULONG)info.AffinityMask;
        info32.Priority=info.Priority;
        info32.BasePriority=info.BasePriority;
        ULONG used=min(len,sizeof(info32));
        if (used) __movsb(out,(const BYTE *)&info32,used);
        if (retlen) *retlen=used;
        return 0;
    }
    case 30: { /* ThreadGroupInformation */
        struct { DWORD mask; WORD group,reserved[3]; } *group=P(2);
        if (retlen) *retlen=sizeof(*group);
        if (len!=sizeof(*group)) return STATUS_INFO_LENGTH_MISMATCH;
        GROUP_AFFINITY affinity;
        NTSTATUS status=NtQueryInformationThread(thread,kind,&affinity,sizeof(affinity),NULL);
        if (status) return status;
        group->mask=(DWORD)affinity.Mask;
        group->group=affinity.Group;
        __stosb((BYTE *)group->reserved,0,sizeof(group->reserved));
        return 0;
    }
    case 29: /* ThreadWow64Context */
    case 42: /* ThreadDynamicCodePolicyInfo */
        return NtQueryInformationThread(thread,kind,out,len,retlen);
    default:
        return (NTSTATUS)0xc0000003;
    }
}

S(GuestCreateThread) {
    struct attributes32 sa;
    if (a[0] && !convert_attributes(&sa,P(0))) return 0;
    if (!a[2] || (a[4]&~(CREATE_SUSPENDED|STACK_SIZE_PARAM_IS_A_RESERVATION))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    struct thread32 *t=prepare_thread32(a[1],a[4],a[6],a[2],a[3]);
    if (!t) return 0;
    /* The broker owns the native stack. The caller's stack size describes
     * the separate x86 stack prepared above, including a guard page. */
    HANDLE thread=CreateThread(a[0] ? &sa.attributes : NULL,0,enter_thread32,t,a[4]&CREATE_SUSPENDED,P(5));
    if (!thread) {
        DWORD error=GetLastError();
        VirtualFree(t,0,MEM_RELEASE);
        SetLastError(error);
    }
    return HandleToLong(thread);
}
S(GuestExitThread) {
    DWORD code=a[0];
    struct thread32 **cpu=thread32_slot(NtCurrentTeb());
    void *allocation=*cpu;
    *cpu=NULL;
    /* The Unix-call dispatch has already switched to the native stack. */
    VirtualFree(allocation,0,MEM_RELEASE);
    ExitThread(code);
}
__attribute__((noreturn)) void start(void)
{
    /* The native Wine loader only registered wow64host. LdrShutdownThread
     * resolves PEB64.ImageBaseAddress in that list for its TLS callbacks.
     * Preserve the guest image separately for PEB32 and resource calls. */
    extern IMAGE_DOS_HEADER __ImageBase;
    HMODULE *native_image=(HMODULE *)((BYTE *)RtlGetCurrentPeb()+0x10);
    image=*native_image;
    *native_image=(HMODULE)&__ImageBase;
    const IMAGE_DOS_HEADER *dos=(void *)image;
    const IMAGE_NT_HEADERS32 *nt=(void *)((BYTE *)image+dos->e_lfanew);
    user_limit=nt->FileHeader.Characteristics&IMAGE_FILE_LARGE_ADDRESS_AWARE ? UINT32_MAX : INT32_MAX;
    default_stack=nt->OptionalHeader.SizeOfStackReserve;
    if (!default_stack) default_stack=65536;
    peb32.image_base=ptr32(image);
    peb32.process_heap=ptr32(GetProcessHeap());
    /* Slot zero is reserved by ntdll. Protect the WoW64 CPU slot before
     * any PE32 DLL initializer can allocate ordinary TLS. */
    if (TlsAlloc()!=1) ExitProcess(ERROR_DLL_INIT_FAILED);
    DWORD entry=Wow64Module(WOW_MODULE_BOOT,0,0,0);
    if (!entry) entry=ptr32(image)+nt->OptionalHeader.AddressOfEntryPoint;
    struct thread32 *t=prepare_thread32(0,0,entry,0,0);
    if (!t) ExitProcess(ERROR_NOT_ENOUGH_MEMORY);
    ExitProcess(enter_thread32(t));
}
