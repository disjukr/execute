/* Wine VM runs on the core side: addresses in a view are guest addresses,
 * while the view tree and NT syscall arguments are private Wasm objects. */
#include "ntstatus.h"
#include "winerror.h"
#include "ddk/wdm.h"
#include "wine/rbtree.h"
#include "../../process/memory.h"
#include "../../process/process-services.h"
__attribute__((import_module("browser"), import_name("guiRequest")))
unsigned gui_request(unsigned,unsigned,unsigned,uint64_t);
#include "wine-virtual.inc"

uint32_t child_virtual_memory_info(uintptr_t address,void *info)
{
    return fill_basic_memory_info((const void *)address,info);
}

uint32_t query_virtual_memory_basic(uintptr_t address,uintptr_t output,size_t bytes)
{
    MEMORY_BASIC_INFORMATION info={0};
    C_ASSERT(sizeof(info)==48);
    if (bytes<sizeof(info)) return STATUS_INFO_LENGTH_MISMATCH;
    if (!guest_can_access(output,sizeof(info),WRITE)) return STATUS_ACCESS_VIOLATION;
    const NTSTATUS status=fill_basic_memory_info((const void *)address,&info);
    if (!status) guest_write(output,&info,sizeof(info));
    return status;
}

void wine_vm_init(uintptr_t start)
{
    address_space_start = (void *)start;
    host_addr_space_limit = user_space_limit;
    wine_rb_init(&views_tree, compare_view);
}

static BOOL fits(const void *addr, SIZE_T size)
{
    uintptr_t offset = (uintptr_t)addr - (uintptr_t)address_space_start;
    uintptr_t limit = (uintptr_t)host_addr_space_limit - (uintptr_t)address_space_start;
    return offset < limit && size <= limit-offset;
}

static void *try_map_free_area(void *low, void *high, ptrdiff_t step, void *candidate,
                               size_t size, int prot)
{
    uintptr_t pos = (uintptr_t)candidate, end = (uintptr_t)high;
    return candidate >= low && pos <= end && size <= end-pos && fits(candidate,size) ? candidate : NULL;
}
static void *alloc_reserved_area(void *low, void *high, size_t size, int top_down,
                                 int prot, size_t mask)
{
    low = max(low, address_space_start);
    high = min(high, host_addr_space_limit);
    if (!size || low >= high || size > (uintptr_t)high-(uintptr_t)low) return NULL;
    return map_free_area(low,high,size,top_down,prot,mask);
}
static NTSTATUS map_fixed_area(void *addr, size_t size, int prot)
{
    if (!size || !fits(addr,size) || find_view_range(addr,size)) return STATUS_CONFLICTING_ADDRESSES;
    return STATUS_SUCCESS;
}

static BYTE get_page_vprot(const void *addr)
{
    uintptr_t va = (uintptr_t)addr;
    BYTE *slab = vm_protections(va >> 21);
    return slab ? slab[(va >> 12) & 511] : 0;
}

/* Wine's get_working_set_ex walks a host pagemap. Committed guest pages
 * are resident, so we can look up each address directly in the view tree
 * and permission map, preserving the input order and duplicate pages. */
uint32_t query_guest_working_set(uintptr_t output,size_t bytes)
{
    MEMORY_WORKING_SET_EX_INFORMATION item;
    C_ASSERT(sizeof(item)==16);
    if (bytes<sizeof(item)) return STATUS_INFO_LENGTH_MISMATCH;
    bytes-=bytes%sizeof(item);
    if (!guest_can_access(output,bytes,READ|WRITE)) return STATUS_ACCESS_VIOLATION;
    struct file_view *view=NULL;
    for (size_t i=0;i<bytes;i+=sizeof(item)) {
        guest_read(&item,output+i,sizeof(item));
        const uintptr_t page=(uintptr_t)item.VirtualAddress&~(uintptr_t)(PAGE-1);
        item.VirtualAttributes.Flags=0;
        if (!view || page-(uintptr_t)view->base>=view->size)
            view=page<VA_LIMIT ? find_view((void *)page,PAGE) : NULL;
        if (view) {
            const BYTE prot=get_page_vprot((void *)page);
            if ((prot&VPROT_COMMITTED) && !(prot&(VPROT_GUARD|VPROT_OFFERED)) &&
                (prot&(VPROT_READ|VPROT_WRITE|VPROT_EXEC|VPROT_WRITECOPY))) {
                item.VirtualAttributes.Valid=1;
                item.VirtualAttributes.Win32Protection=get_win32_prot(prot,view->protect);
                item.VirtualAttributes.Shared=!is_view_valloc(view);
                item.VirtualAttributes.ShareCount=item.VirtualAttributes.Shared;
                item.VirtualAttributes.Locked=!!guest_page_locked(page);
            }
        }
        guest_write(output+i+offsetof(MEMORY_WORKING_SET_EX_INFORMATION,VirtualAttributes),
                    &item.VirtualAttributes,sizeof(item.VirtualAttributes));
    }
    return STATUS_SUCCESS;
}
static void set_view_page_vprot(const struct file_view *view,void *addr,size_t size,BYTE prot)
{
    if (!size) return;
    if (!fits(addr,size) || ((uintptr_t)addr & page_mask)) __builtin_trap();
    size = ROUND_SIZE(0,size,page_mask);
    uintptr_t start=(uintptr_t)addr;
    if (!prot) vm_clear(start,size);
    else {
        const int write_watch=view && (view->protect&VPROT_WRITEWATCH);
        prot &= ~VPROT_WRITEWATCH;
        unsigned rights=get_unix_prot(prot);
        const int private_view=view && is_view_valloc(view);
        for (uintptr_t va=start; va<start+size; va+=PAGE)
            vm_install(va,prot,rights,prot&VPROT_COMMITTED,private_view,write_watch);
    }
    invalidate_pages(start,start+size);
}
static void set_page_vprot(void *addr,size_t size,BYTE prot)
{
    set_view_page_vprot(prot && size ? find_view(addr,size) : NULL,addr,size,prot);
}
/* Section mapping uses the same Wine view tree and allocation search as private VM. */
static uintptr_t reserve_view(uintptr_t addr, size_t size, unsigned type)
{
    struct file_view *view;
    if (!size || size % PAGE || addr % PAGE) return 0;
    unsigned prot = type | VPROT_READ | VPROT_WRITE | VPROT_EXEC;
    if (map_view(&view,(void *)addr,size,0,prot,0,0,granularity_mask)) return 0;
    return (uintptr_t)view->base;
}
uintptr_t reserve_startup(uintptr_t addr, size_t size)
{
    return reserve_view(addr, size, SEC_FILE);
}

/* An AMD64 stack has a private reservation, a committed suffix and a
 * moving PAGE_GUARD range. The TEB reports the low address of the
 * accessible suffix and keeps the allocation base separately. */
static uintptr_t stack_guard_base(uintptr_t base,uintptr_t limit,size_t guarantee)
{
    size_t bytes=max(2*PAGE,guarantee)+PAGE;
    return limit-base>bytes ? limit-bytes : base;
}

uint32_t allocate_guest_stack(uintptr_t *bottom,size_t reserve,size_t commit,uintptr_t *limit)
{
    struct file_view *view;
    const BYTE writable=VPROT_READ|VPROT_WRITE|VPROT_COMMITTED;
    commit=ROUND_SIZE(0,max(commit,(size_t)PAGE),page_mask);
    if (commit>reserve || reserve>=VA_LIMIT) return STATUS_NO_MEMORY;
    begin_mapping();
    NTSTATUS status=map_view(&view,(void *)*bottom,reserve,MEM_RESERVE|(*bottom ? 0 : MEM_TOP_DOWN),
                             VPROT_READ|VPROT_WRITE,0,0,granularity_mask);
    if (!status) {
        uintptr_t base=(uintptr_t)view->base, top=base+reserve, start=top-commit;
        uintptr_t guard=stack_guard_base(base,start,0);
        if (vm_prepare(guard,top-guard)) {
            set_view_page_vprot(view,(void *)start,commit,writable);
            set_view_page_vprot(view,(void *)guard,start-guard,writable|VPROT_GUARD);
            *bottom=base;
            *limit=start;
        } else {
            delete_view(view);
            status=STATUS_NO_MEMORY;
        }
    }
    end_mapping();
    return status;
}

uint32_t grow_guest_stack(uintptr_t teb,uintptr_t bottom,uintptr_t *limit,uintptr_t address)
{
    const BYTE writable=VPROT_READ|VPROT_WRITE|VPROT_COMMITTED;
    const uintptr_t start=address&~page_mask;
    NTSTATUS status=STATUS_ACCESS_VIOLATION;
    begin_mapping();
    const struct file_view *view=find_view((void *)start,PAGE);
    const uintptr_t field=teb+offsetof(TEB,Tib.StackLimit);
    if (!view || (uintptr_t)view->base!=bottom ||
        get_page_vprot((void *)start)!=(writable|VPROT_GUARD) ||
        !guest_can_access(field,sizeof(*limit),READ|WRITE)) goto done;
    uintptr_t current;
    guest_read(&current,field,sizeof(current));
    if (current!=*limit) goto done; /* A different fiber owns the TEB. */
    ULONG guarantee=0;
    const uintptr_t guaranteed=teb+offsetof(TEB,GuaranteedStackBytes);
    if (guest_can_access(guaranteed,sizeof(guarantee),READ))
        guest_read(&guarantee,guaranteed,sizeof(guarantee));
    uintptr_t guard=stack_guard_base(bottom,start,ROUND_SIZE(0,(size_t)guarantee,page_mask));
    status=STATUS_STACK_OVERFLOW;
    if (guard==bottom || !vm_prepare(guard,*limit-guard)) goto done;
    set_view_page_vprot(view,(void *)guard,start-guard,writable|VPROT_GUARD);
    set_view_page_vprot(view,(void *)start,*limit-start,writable);
    *limit=start;
    guest_write(field,limit,sizeof(*limit));
    status=STATUS_SUCCESS;
done:
    end_mapping();
    return status;
}

void map_page(uintptr_t va, unsigned rights)
{
    void *addr = (void *)va;
    struct file_view *view = find_view(addr,PAGE);
    if (!view || !(view->protect & SEC_FILE) || va%PAGE || rights>7) __builtin_trap();
    set_view_page_vprot(view,addr,PAGE,rights | VPROT_COMMITTED);
}

/* Windows and Wine expose this per-process page at a fixed guest address.
 * It is seeded from guest properties, never copied from the remote host. */
int map_shared_user_data(unsigned processors, unsigned physical_pages, const unsigned locales[3])
{
    struct file_view *view;
    uintptr_t address = EXECUTE_SHARED_USER_DATA;
    C_ASSERT(sizeof(KUSER_SHARED_DATA) <= EXECUTE_LOCALE_OFFSET);
    C_ASSERT(offsetof(KUSER_SHARED_DATA, UserModeGlobalLogger) == 0x380);
    C_ASSERT(offsetof(KUSER_SHARED_DATA, CyclesPerYield) == 0x2d6);
    C_ASSERT(offsetof(KUSER_SHARED_DATA, NumberOfPhysicalPages) == 0x2e8);
    if (map_view(&view, (void *)address, PAGE, 0, SEC_FILE | VPROT_READ, 0, 0, 0) ||
        !vm_prepare_contiguous(address, PAGE)) return FALSE;
    map_page(address, READ);
    /* The host-side mapping initializes the backing page; guest permissions
     * stay read-only, including through NtProtectVirtualMemory's section checks. */
    KUSER_SHARED_DATA *data = vm_host(address);
    __builtin_memcpy((BYTE *)data + EXECUTE_LOCALE_OFFSET, locales, 3 * sizeof(unsigned));
    static const WCHAR system_root[] = L"C:\\Windows";
    __builtin_memcpy(data->NtSystemRoot, system_root, sizeof(system_root));
    data->ImageNumberLow = IMAGE_FILE_MACHINE_I386;
    data->ImageNumberHigh = IMAGE_FILE_MACHINE_AMD64;
    /* Match RtlGetVersion and the PEB even for readers that access the
     * read-only shared page directly, before the first DLL attaches. */
    static const RTL_OSVERSIONINFOEXW version =
#include "wine-shared-version.inc"
    ;
    data->NtMajorVersion = version.dwMajorVersion;
    data->NtMinorVersion = version.dwMinorVersion;
    data->NtBuildNumber = version.dwBuildNumber;
    data->NtProductType = version.wProductType;
    data->ProductTypeIsValid = TRUE;
    /* On a Windows desktop the shared mask includes Terminal Services
     * even when OSVERSIONINFOEX only reports SINGLEUSERTS. */
    data->SuiteMask = version.wSuiteMask | VER_SUITE_TERMINAL;
    data->NativeProcessorArchitecture = PROCESSOR_ARCHITECTURE_AMD64;
    data->ActiveProcessorCount = processors;
    data->NumberOfPhysicalPages = physical_pages;
    /* Like Wine, the process clock counts milliseconds, so converting
     * shared ticks to milliseconds uses a 1.0 fixed-point multiplier. */
    data->TickCountMultiplier = 1u << 24;
    data->ActiveGroupCount = 1;
    data->UnparkedProcessorCount = processors;
    /* kwemu models PAUSE as one instruction and RDTSC advances 10 ticks per instruction. */
    data->CyclesPerYield = 10;
    /* One stable revision for the guest's empty feature override stores. */
    data->FeatureConfigurationChangeStamp.LowPart = 1;
    data->NXSupportPolicy = NX_SUPPORT_POLICY_OPTIN;
    /* These features are implemented by Execute's AMD64 interpreter and JIT.
     * Leave optional extensions disabled until their guest paths are verified. */
    data->ProcessorFeatures[PF_COMPARE_EXCHANGE_DOUBLE] = TRUE;
    data->ProcessorFeatures[PF_MMX_INSTRUCTIONS_AVAILABLE] = TRUE;
    data->ProcessorFeatures[PF_XMMI_INSTRUCTIONS_AVAILABLE] = TRUE;
    data->ProcessorFeatures[PF_XMMI64_INSTRUCTIONS_AVAILABLE] = TRUE;
    data->ProcessorFeatures[PF_RDTSC_INSTRUCTION_AVAILABLE] = TRUE;
    data->ProcessorFeatures[PF_NX_ENABLED] = TRUE;
    data->ProcessorFeatures[PF_COMPARE_EXCHANGE128] = TRUE;
    data->QpcFrequency = EXECUTE_QPC_FREQUENCY;
    /* The shared page advertises the guest's counter frequency, but leaves
     * the direct timer path and ETW logger disabled. */
    return TRUE;
}

/* Wine server/fd.c publishes KSYSTEM_TIME in this order. A 32-bit reader
 * accepts the low word only if the two high words match. */
static void publish_system_time(volatile KSYSTEM_TIME *dest, uint64_t value)
{
    __atomic_store_n(&dest->High2Time, (LONG)(value >> 32), __ATOMIC_SEQ_CST);
    __atomic_store_n(&dest->LowPart, (ULONG)value, __ATOMIC_SEQ_CST);
    __atomic_store_n(&dest->High1Time, (LONG)(value >> 32), __ATOMIC_SEQ_CST);
}

__attribute__((export_name("updateSharedClock")))
void update_shared_clock(uint64_t ticks, uint64_t utc)
{
    /* Workers can sample the shared origin concurrently and reach this
     * point out of order. Never move the process uptime backwards. */
    static unsigned publishing;
    if (__atomic_exchange_n(&publishing,1,__ATOMIC_ACQUIRE)) return;
    KUSER_SHARED_DATA *data = vm_host(EXECUTE_SHARED_USER_DATA);
    if (ticks >= data->TickCountQuad) {
        publish_system_time(&data->SystemTime,utc);
        publish_system_time(&data->InterruptTime,ticks*10000);
        publish_system_time(&data->TickCount,ticks);
    }
    __atomic_store_n(&publishing,0,__ATOMIC_RELEASE);
}

uint64_t guest_physical_memory(void)
{
    const KUSER_SHARED_DATA *shared = vm_host(EXECUTE_SHARED_USER_DATA);
    return (uint64_t)shared->NumberOfPhysicalPages * PAGE;
}

/* Only the guest's own basic topology and address-space geometry.
 * Native DLLs must never forward this service to the real kernel. */
static uint32_t query_guest_processor_topology(uintptr_t buffer,unsigned size,uintptr_t returned)
{
    const KUSER_SHARED_DATA *shared=vm_host(EXECUTE_SHARED_USER_DATA);
    const unsigned processors=min(shared->ActiveProcessorCount,64);
    const ULONG needed=(processors+2)*sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION);
    C_ASSERT(sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION)==32);
    if (returned && !guest_can_access(returned,4,WRITE)) return STATUS_ACCESS_VIOLATION;
    if (size<needed) {
        if (returned) guest_write(returned,&needed,4);
        return STATUS_INFO_LENGTH_MISMATCH;
    }
    if (!guest_can_access(buffer,needed,WRITE)) return STATUS_ACCESS_VIOLATION;
    /* Treat each guest vCPU as a core. Report one guest package and NUMA node
     * without inferring the host's cache, socket or SMT layout. */
    SYSTEM_LOGICAL_PROCESSOR_INFORMATION entry={0};
    entry.Relationship=RelationProcessorCore;
    for (unsigned i=0;i<processors;++i) {
        entry.ProcessorMask=(ULONG_PTR)1<<i;
        guest_write(buffer+i*sizeof(entry),&entry,sizeof(entry));
    }
    entry.ProcessorMask=processors>=64 ? ~(ULONG_PTR)0 : ((ULONG_PTR)1<<processors)-1;
    entry.Relationship=RelationNumaNode;
    guest_write(buffer+processors*sizeof(entry),&entry,sizeof(entry));
    entry.Relationship=RelationProcessorPackage;
    guest_write(buffer+(processors+1)*sizeof(entry),&entry,sizeof(entry));
    if (returned) guest_write(returned,&needed,4);
    return STATUS_SUCCESS;
}

/* Use the same virtual topology as the legacy query above. The extended
 * records are variable length, even with a single processor group. */
static NTSTATUS query_guest_topology_ex(ULONG filter,uintptr_t output,ULONG size,uintptr_t length)
{
    const KUSER_SHARED_DATA *shared=vm_host(EXECUTE_SHARED_USER_DATA);
    const unsigned cpus=min(shared->ActiveProcessorCount,64);
    const ULONG_PTR mask=cpus==64 ? ~(ULONG_PTR)0 : ((ULONG_PTR)1<<cpus)-1;
    typedef SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX record;
    const ULONG processor_size=FIELD_OFFSET(record,Processor.GroupMask[1]);
    const ULONG node_size=FIELD_OFFSET(record,NumaNode.GroupMasks[1]);
    const ULONG group_size=FIELD_OFFSET(record,Group.GroupInfo[1]);
    BOOL all=filter==RelationAll;
    BOOL cores=all || filter==RelationProcessorCore;
    BOOL package=all || filter==RelationProcessorPackage;
    BOOL node=all || filter==RelationNumaNode || filter==RelationNumaNodeEx;
    BOOL group=all || filter==RelationGroup;
    ULONG needed=(cores*cpus+package)*processor_size+node*node_size+group*group_size;
    if (!needed && filter!=RelationCache) return STATUS_INVALID_PARAMETER;
    if (length) {
        if (!guest_can_access(length,4,WRITE)) return STATUS_ACCESS_VIOLATION;
        guest_write(length,&needed,4);
    }
    if (size<needed) return STATUS_INFO_LENGTH_MISMATCH;
    if (needed && !guest_can_access(output,needed,WRITE)) return STATUS_ACCESS_VIOLATION;
    if (cores || package) {
        record entry={.Size=processor_size,.Relationship=RelationProcessorCore};
        entry.Processor.GroupCount=1;
        if (cores) for (unsigned i=0;i<cpus;i++) {
            entry.Processor.GroupMask[0].Mask=(ULONG_PTR)1<<i;
            guest_write(output,&entry,processor_size);
            output+=processor_size;
        }
        if (package) {
            entry.Relationship=RelationProcessorPackage;
            entry.Processor.GroupMask[0].Mask=mask;
            guest_write(output,&entry,processor_size);
            output+=processor_size;
        }
    }
    if (node) {
        record entry={.Size=node_size,.Relationship=filter==RelationNumaNodeEx ? RelationNumaNodeEx : RelationNumaNode};
        entry.NumaNode.GroupCount=1;
        entry.NumaNode.GroupMask.Mask=mask;
        guest_write(output,&entry,node_size);
        output+=node_size;
    }
    if (group) {
        record entry={.Size=group_size,.Relationship=RelationGroup};
        entry.Group.MaximumGroupCount=entry.Group.ActiveGroupCount=1;
        entry.Group.GroupInfo[0].MaximumProcessorCount=entry.Group.GroupInfo[0].ActiveProcessorCount=cpus;
        entry.Group.GroupInfo[0].ActiveProcessorMask=mask;
        guest_write(output,&entry,group_size);
    }
    return STATUS_SUCCESS;
}

uint32_t query_guest_system_information_ex(unsigned kind,uintptr_t input,unsigned input_size,
                                           uintptr_t output,unsigned size,uintptr_t length)
{
    if (kind==SystemLogicalProcessorInformationEx) {
        ULONG filter;
        if (input_size!=sizeof(filter)) return STATUS_INFO_LENGTH_MISMATCH;
        if (!guest_can_access(input,sizeof(filter),READ)) return STATUS_ACCESS_VIOLATION;
        guest_read(&filter,input,sizeof(filter));
        return query_guest_topology_ex(filter,output,size,length);
    }
    if (kind!=SystemLogicalProcessorInformation) return STATUS_INVALID_INFO_CLASS;
    if (input_size!=2) return STATUS_INFO_LENGTH_MISMATCH;
    USHORT group;
    if (!guest_can_access(input,2,READ)) return STATUS_ACCESS_VIOLATION;
    guest_read(&group,input,2);
    if (group!=0) return STATUS_INVALID_PARAMETER;
    return query_guest_processor_topology(output,size,length);
}
/* Wine's RSMB provider exposes table ID zero. Describe only the virtual
 * machine, without a host system identifier or serial number. The raw
 * SMBIOS data contains a type 1 system and a type 127 end marker. */
static NTSTATUS guest_firmware_information(uintptr_t buffer,unsigned size,uintptr_t length)
{
    static const struct {
        BYTE method,major,minor,revision;
        ULONG length;
        BYTE system[27];
        char strings[sizeof("Execute\0WebAssembly\0")];
        BYTE end[6];
    } smbios={
        0,2,7,0,27+sizeof("Execute\0WebAssembly\0")+6,
        {1,27,0,0,1,2,[24]=2}, "Execute\0WebAssembly\0", {127,4,1,0,0,0}
    };
    SYSTEM_FIRMWARE_TABLE_INFORMATION info;
    const ULONG header=offsetof(SYSTEM_FIRMWARE_TABLE_INFORMATION,TableBuffer);
    const ULONG id=0;
    const void *data;
    if (length && !guest_can_access(length,sizeof(ULONG),WRITE)) return STATUS_ACCESS_VIOLATION;
    if (size<header) {
        if (length) guest_write(length,&header,sizeof(header));
        return STATUS_INFO_LENGTH_MISMATCH;
    }
    if (!guest_can_access(buffer,header,READ|WRITE)) return STATUS_ACCESS_VIOLATION;
    guest_read(&info,buffer,header);
    if (info.ProviderSignature!=0x52534d42) return STATUS_NOT_IMPLEMENTED;
    if (info.Action==SystemFirmwareTable_Enumerate) {
        info.TableBufferLength=sizeof(id);
        data=&id;
    } else if (info.Action==SystemFirmwareTable_Get) {
        info.TableBufferLength=8+smbios.length;
        data=&smbios;
    } else return STATUS_NOT_IMPLEMENTED;
    const ULONG needed=header+info.TableBufferLength;
    if (length) guest_write(length,&needed,sizeof(needed));
    guest_write(buffer,&info,header);
    if (size<needed) return STATUS_BUFFER_TOO_SMALL;
    if (!guest_can_access(buffer,needed,WRITE)) return STATUS_ACCESS_VIOLATION;
    guest_write(buffer+header,data,info.TableBufferLength);
    return STATUS_SUCCESS;
}

uint32_t query_guest_system_information(unsigned kind, uintptr_t buffer, unsigned size, uintptr_t length)
{
    if (kind==SystemFirmwareTableInformation) return guest_firmware_information(buffer,size,length);
    if (kind==SystemProcessInformation || kind==SystemExtendedProcessInformation)
    {
        if (length && !guest_can_access(length,sizeof(ULONG),WRITE)) return STATUS_ACCESS_VIOLATION;
        ULONG needed=gui_request(kind==SystemExtendedProcessInformation,GUI_PROCESS_SNAPSHOT,size,buffer);
        if (needed>=0x80000000u) return needed;
        if (length) guest_write(length,&needed,sizeof(needed));
        return size<needed ? STATUS_INFO_LENGTH_MISMATCH : STATUS_SUCCESS;
    }
    if (kind==SystemLogicalProcessorInformation) return query_guest_processor_topology(buffer,size,length);
    if (kind==SystemNumaProcessorMap)
    {
        /* Wine returns just HighestNodeNumber for a short query. The
         * guest topology above places all virtual CPUs in group/node 0. */
        const ULONG full=FIELD_OFFSET(SYSTEM_NUMA_INFORMATION,ActiveProcessorsGroupAffinity[1]);
        const ULONG needed=size<full ? sizeof(ULONG) : full;
        if (length && !guest_can_access(length,sizeof(needed),WRITE)) return STATUS_ACCESS_VIOLATION;
        if (length) guest_write(length,&needed,sizeof(needed));
        if (size<needed) return STATUS_INFO_LENGTH_MISMATCH;
        if (!guest_can_access(buffer,needed,WRITE)) return STATUS_ACCESS_VIOLATION;
        const KUSER_SHARED_DATA *shared=vm_host(EXECUTE_SHARED_USER_DATA);
        const unsigned cpus=min(shared->ActiveProcessorCount,64);
        SYSTEM_NUMA_INFORMATION info={0};
        info.ActiveProcessorsGroupAffinity[0].Mask=cpus==64 ? ~(ULONG_PTR)0 : ((ULONG_PTR)1<<cpus)-1;
        guest_write(buffer,&info,needed);
        return STATUS_SUCCESS;
    }
    if (kind==SystemRecommendedSharedDataAlignment)
    {
        /* Wine ntdll/unix/system.c uses a cache line for the AMD64 target. */
        const DWORD alignment=64, bytes=sizeof(alignment);
        if (length && !guest_can_access(length,bytes,WRITE)) return STATUS_ACCESS_VIOLATION;
        if (length) guest_write(length,&bytes,sizeof(bytes));
        if (size<bytes) return STATUS_INFO_LENGTH_MISMATCH;
        if (!guest_can_access(buffer,bytes,WRITE)) return STATUS_ACCESS_VIOLATION;
        guest_write(buffer,&alignment,bytes);
        return STATUS_SUCCESS;
    }
    if (kind==SystemPerformanceInformation) {
        const ULONG needed=sizeof(SYSTEM_PERFORMANCE_INFORMATION);
        if (length && !guest_can_access(length,sizeof(needed),WRITE)) return STATUS_ACCESS_VIOLATION;
        if (length) guest_write(length,&needed,sizeof(needed));
        if (size<needed) return STATUS_INFO_LENGTH_MISMATCH;
        if (!guest_can_access(buffer,needed,WRITE)) return STATUS_ACCESS_VIOLATION;
        /* Each Wasm address space has its own physical memory budget and
         * no swap or separate kernel pool. Match GlobalMemoryStatusEx. */
        const KUSER_SHARED_DATA *shared=vm_host(EXECUTE_SHARED_USER_DATA);
        const ULONG pages=shared->NumberOfPhysicalPages;
        const struct vm_usage vm=current_vm_usage();
        SYSTEM_PERFORMANCE_INFORMATION perf={0};
        perf.AvailablePages=pages-min(pages,vm.resident/PAGE);
        perf.TotalCommitLimit=pages;
        perf.TotalCommittedPages=min(pages,vm.private_commit/PAGE);
        perf.PeakCommitment=min(pages,vm.peak_private_commit/PAGE);
        guest_write(buffer,&perf,needed);
        return STATUS_SUCCESS;
    }
    if (kind != SystemBasicInformation && kind != SystemCpuInformation) return STATUS_INVALID_INFO_CLASS;
    const ULONG needed = kind == SystemCpuInformation ? sizeof(SYSTEM_CPU_INFORMATION) : sizeof(SYSTEM_BASIC_INFORMATION);
    if (length && !guest_can_access(length, sizeof(needed), WRITE)) return STATUS_ACCESS_VIOLATION;
    if (size != needed)
    {
        if (length) guest_write(length, &needed, sizeof(needed));
        return STATUS_INFO_LENGTH_MISMATCH;
    }
    if (!guest_can_access(buffer, needed, WRITE)) return STATUS_ACCESS_VIOLATION;
    const KUSER_SHARED_DATA *shared = vm_host(EXECUTE_SHARED_USER_DATA);
    const unsigned processors = shared->ActiveProcessorCount;
    if (kind == SystemCpuInformation)
    {
        SYSTEM_CPU_INFORMATION cpu = {0};
        cpu.ProcessorArchitecture = shared->NativeProcessorArchitecture;
        /* CPUID leaf 1 EAX = 000a0671 in unkernel. */
        cpu.ProcessorLevel = 6;
        cpu.ProcessorRevision = 0xa701;
        cpu.MaximumProcessors = processors;
        guest_write(buffer, &cpu, sizeof(cpu));
        if (length) guest_write(length, &needed, sizeof(needed));
        return STATUS_SUCCESS;
    }
    const ULONG pages = shared->NumberOfPhysicalPages;
    SYSTEM_BASIC_INFORMATION basic = {0};
    C_ASSERT(sizeof(SYSTEM_BASIC_INFORMATION) == 64);
    basic.PageSize = PAGE;
    basic.MmLowestPhysicalPage = 1;
    basic.MmHighestPhysicalPage = pages;
    basic.MmNumberOfPhysicalPages = pages;
    basic.AllocationGranularity = granularity_mask + 1;
    basic.LowestUserAddress = address_space_start;
    basic.HighestUserAddress = (char *)host_addr_space_limit - 1;
    basic.NumberOfProcessors = processors;
    basic.ActiveProcessorsAffinityMask = processors >= 64 ? ~(ULONG_PTR)0 : ((ULONG_PTR)1 << processors) - 1;
    guest_write(buffer, &basic, needed);
    if (length) guest_write(length, &needed, sizeof(needed));
    return STATUS_SUCCESS;
}

uint32_t query_guest_thread_information(uint64_t mask, unsigned kind, uintptr_t buffer,
                                       unsigned size, uintptr_t returned, uintptr_t teb,
                                       unsigned pid, unsigned tid)
{
    if (kind==ThreadGroupInformation) {
        const ULONG needed=sizeof(GROUP_AFFINITY);
        if (returned && !guest_can_access(returned,4,WRITE)) return STATUS_ACCESS_VIOLATION;
        if (returned) guest_write(returned,&needed,4);
        if (size!=needed) return STATUS_INFO_LENGTH_MISMATCH;
        if (!guest_can_access(buffer,needed,WRITE)) return STATUS_ACCESS_VIOLATION;
        GROUP_AFFINITY affinity={.Mask=mask};
        guest_write(buffer,&affinity,needed);
        return STATUS_SUCCESS;
    }
    if (kind!=ThreadBasicInformation) return STATUS_INVALID_INFO_CLASS;
    if (returned && !guest_can_access(returned,4,WRITE)) return STATUS_ACCESS_VIOLATION;
    const ULONG length=min(size,sizeof(THREAD_BASIC_INFORMATION));
    if (buffer && length && !guest_can_access(buffer,length,WRITE)) return STATUS_ACCESS_VIOLATION;
    THREAD_BASIC_INFORMATION info={0};
    C_ASSERT(sizeof(info)==48);
    info.ExitStatus=STATUS_PENDING; /* The querying thread is running. */
    info.TebBaseAddress=(void *)teb;
    info.ClientId.UniqueProcess=ULongToHandle(pid);
    info.ClientId.UniqueThread=ULongToHandle(tid);
    info.AffinityMask=mask;
    /* The browser scheduler has a single normal-priority guest class. */
    info.Priority=info.BasePriority=8;
    if (buffer && length) guest_write(buffer,&info,length);
    if (returned) guest_write(returned,&length,4);
    return STATUS_SUCCESS;
}
/* AMD64 base server data consumed by native Windows kernelbase at process
 * attach. The guest base server does not contact the host or supply host
 * pointers. Only the static directory information is implemented. */
struct guest_base_server {
    UNICODE_STRING windows, system, objects;
    unsigned char reserved[0x9e8 - 3 * sizeof(UNICODE_STRING)];
    uintptr_t self;
};
C_ASSERT(offsetof(struct guest_base_server,self) == 0x9e8);

struct guest_base_section {
    uintptr_t servers[4];
    struct guest_base_server base;
    WCHAR windows[sizeof(L"C:\\Windows") / sizeof(WCHAR)];
    WCHAR system[sizeof(L"C:\\Windows\\System32") / sizeof(WCHAR)];
    WCHAR objects[sizeof(L"\\BaseNamedObjects") / sizeof(WCHAR)];
};
C_ASSERT(sizeof(struct guest_base_section) <= PAGE);
static uintptr_t base_section;

uint32_t connect_guest_base_server(uintptr_t peb, unsigned server, uintptr_t input, unsigned size, uintptr_t server_flag)
{
    if (server != 1) return STATUS_NOT_SUPPORTED;
    if (server_flag && !guest_can_access(server_flag,1,WRITE)) return STATUS_ACCESS_VIOLATION;
    /* Kernelbase provides its console callback. No console-server messaging
     * or callback execution is supported by this static-data handshake. */
    if (size != sizeof(uintptr_t)) return STATUS_INFO_LENGTH_MISMATCH;
    if (!guest_can_access(input,size,READ)) return STATUS_ACCESS_VIOLATION;
    begin_mapping();
    NTSTATUS status = STATUS_SUCCESS;
    if (!base_section) {
        struct file_view *view;
        status = map_view(&view,NULL,PAGE,0,SEC_FILE | VPROT_READ,0,0,granularity_mask);
        if (!status && !vm_prepare_contiguous((uintptr_t)view->base,PAGE)) {
            delete_view(view);
            status = STATUS_NO_MEMORY;
        }
        if (!status) {
            base_section = (uintptr_t)view->base;
            map_page(base_section,READ);
            struct guest_base_section *data = vm_host(base_section);
            data->servers[1] = data->base.self = base_section + offsetof(struct guest_base_section,base);
#define BASE_STRING(member,value) do { \
    static const WCHAR s[] = value; \
    __builtin_memcpy(data->member,s,sizeof(s)); \
    data->base.member.Length = sizeof(s)-sizeof(WCHAR); \
    data->base.member.MaximumLength = sizeof(s); \
    data->base.member.Buffer = (WCHAR *)(base_section+offsetof(struct guest_base_section,member)); \
} while (0)
            BASE_STRING(windows,L"C:\\Windows");
            BASE_STRING(system,L"C:\\Windows\\System32");
            BASE_STRING(objects,L"\\BaseNamedObjects");
#undef BASE_STRING
        }
    }
    end_mapping();
    if (status) return status;
    guest_write(peb+offsetof(PEB,ReadOnlySharedMemoryBase),&base_section,sizeof(base_section));
    guest_write(peb+offsetof(PEB,ReadOnlyStaticServerData),&base_section,sizeof(base_section));
    guest_write(peb+offsetof(PEB,CsrServerReadOnlySharedMemoryBase),&base_section,sizeof(base_section));
    if (server_flag) {
        const BOOLEAN is_server = FALSE;
        guest_write(server_flag,&is_server,sizeof(is_server));
    }
    return STATUS_SUCCESS;
}

#include "guest-token.h"

/* Section names and handles are local to this guest process. A name is
 * removed when its last handle closes; mapped views still own the frames. */
__attribute__((import_module("browser"),import_name("fileInformation")))
extern unsigned browser_file_information(unsigned handle,unsigned operation,uint64_t *value);
__attribute__((import_module("browser"),import_name("fileReadSection")))
extern unsigned browser_read_file_section(unsigned handle,void *frames,uint64_t length,unsigned executable);
__attribute__((import_module("browser"),import_name("knownDllImage")))
extern unsigned browser_known_dll_image(const WCHAR *name,unsigned chars,BOOL insensitive,
                                         BOOL i386,void *dest,unsigned capacity);
enum file_mapping_operation { FILE_MAP_BEGIN, FILE_MAP_SYNC, FILE_MAP_DETACH, FILE_MAP_RELEASE };
__attribute__((import_module("browser"),import_name("fileMapping")))
extern unsigned browser_file_mapping(unsigned handle,unsigned operation,void *frames,size_t length,size_t offset);

struct guest_section {
    struct guest_section *next;
    void *frames;
    size_t size, refs, handles;
    size_t image_size, headers, file_length;
    struct vm_image *pages;
    BOOL no_execute;
    uintptr_t heap_base, heap_size;
    unsigned protection, attributes, chars, mapping;
    WCHAR name[MAX_PATH];
};
enum { HANDLE_FLAG_INHERIT=1, HANDLE_FLAG_PROTECT_FROM_CLOSE=2 };
struct guest_section_handle {
    struct guest_section_handle *next;
    struct guest_section *section;
    uint64_t handle;
    unsigned access,flags;
};
struct guest_section_view {
    struct guest_section_view *next;
    struct guest_section *section;
    struct file_view *view;
    BOOL dib_owned;
    size_t offset;
};
static struct guest_section *guest_sections;
static struct guest_section_handle *guest_section_handles;
static struct guest_section_view *guest_section_views;
static uint64_t section_serial;
/* The broker reserves the upper half for handles delivered by another
 * process, without requiring the recipient to be running at that time. */
#define REMOTE_SECTION_BIT 0x10000000u
#define LOCAL_SECTION_LIMIT ((REMOTE_SECTION_BIT-1)>>2)
static unsigned section_objects,section_handles,max_section_objects,max_section_handles;

struct guest_section_name {
    WCHAR text[MAX_PATH];
    unsigned chars, flags, known_prefix;
};
static const WCHAR known_dlls[]=L"\\KnownDlls\\",known_dlls32[]=L"\\KnownDlls32\\";

WINE_IMPORT("RtlUpcaseUnicodeChar") uint16_t guest_section_upcase(uint16_t);

static BOOL section_name_equal(const WCHAR *a,const WCHAR *b,unsigned chars,BOOL insensitive)
{
    for (unsigned i=0;i<chars;i++) {
        if (a[i]==b[i]) continue;
        if (!insensitive || guest_section_upcase(a[i])!=guest_section_upcase(b[i])) return FALSE;
    }
    return TRUE;
}

static NTSTATUS guest_object_acl(uintptr_t address,BOOL mandatory,BOOL reopen)
{
    ACL acl;
    if (!guest_can_access(address,sizeof(acl),READ)) return STATUS_ACCESS_VIOLATION;
    guest_read(&acl,address,sizeof(acl));
    if (acl.AclRevision!=ACL_REVISION || acl.AclSize<sizeof(acl)) return STATUS_INVALID_ACL;
    if (!guest_can_access(address,acl.AclSize,READ)) return STATUS_ACCESS_VIOLATION;
    unsigned offset=sizeof(acl);
    BOOL allowed=mandatory || !reopen;
    for (unsigned i=0;i<acl.AceCount;i++) {
        struct { ACE_HEADER header; DWORD mask; SID sid; } ace;
        if (acl.AclSize-offset<sizeof(ace)) return STATUS_INVALID_ACL;
        guest_read(&ace,address+offset,sizeof(ace));
        if (ace.header.AceSize>acl.AclSize-offset || ace.sid.Revision!=SID_REVISION ||
            !ace.sid.SubAuthorityCount || ace.sid.SubAuthorityCount>SID_MAX_SUB_AUTHORITIES ||
            ace.header.AceSize!=16+4*ace.sid.SubAuthorityCount) return STATUS_INVALID_ACL;
        const BYTE *authority=ace.sid.IdentifierAuthority.Value;
        if (authority[0] || authority[1] || authority[2] || authority[3] || authority[4])
            return STATUS_NOT_SUPPORTED;
        if (mandatory) {
            if (ace.header.AceType!=SYSTEM_MANDATORY_LABEL_ACE_TYPE || authority[5]!=16 ||
                ace.sid.SubAuthorityCount!=1 || ace.sid.SubAuthority[0]>SECURITY_MANDATORY_MEDIUM_RID)
                return STATUS_NOT_SUPPORTED;
        } else {
            if (ace.header.AceType!=ACCESS_ALLOWED_ACE_TYPE &&
                (reopen || ace.header.AceType!=ACCESS_DENIED_ACE_TYPE)) return STATUS_NOT_SUPPORTED;
            if (authority[5]==5 && ace.sid.SubAuthorityCount==5 &&
                ace.sid.SubAuthority[0]==SECURITY_NT_NON_UNIQUE &&
                !(ace.header.AceFlags&INHERIT_ONLY_ACE) && (ace.mask&GENERIC_ALL)) {
                DWORD tail[4];
                guest_read(tail,address+offset+sizeof(ace),sizeof(tail));
                if (!tail[0] && !tail[1] && !tail[2] && tail[3]==1000) allowed=TRUE;
            }
        }
        offset+=ace.header.AceSize;
    }
    return allowed ? STATUS_SUCCESS : STATUS_ACCESS_DENIED;
}

/* The creator receives a handle to a new anonymous object. It has no
 * name to reopen with different rights. Validate the supplied ACLs,
 * including absolute SECURITY_ATTRIBUTES from native callers. Named
 * sections must additionally allow re-opening by the guest identity. */
uint32_t validate_guest_object_descriptor(uintptr_t address,int reopen)
{
    SECURITY_DESCRIPTOR_RELATIVE sd;
    if (!guest_can_access(address,sizeof(sd),READ)) return STATUS_ACCESS_VIOLATION;
    guest_read(&sd,address,sizeof(sd));
    if (sd.Revision!=SECURITY_DESCRIPTOR_REVISION || !(sd.Control&SE_DACL_PRESENT))
        return STATUS_NOT_SUPPORTED;
    uintptr_t dacl=0,sacl=0;
    if (sd.Control&SE_SELF_RELATIVE) {
        if (sd.Owner || sd.Group) return STATUS_NOT_SUPPORTED;
        if (sd.Dacl) dacl=address+sd.Dacl;
        if (sd.Sacl) sacl=address+sd.Sacl;
    } else {
        SECURITY_DESCRIPTOR absolute;
        if (!guest_can_access(address,sizeof(absolute),READ)) return STATUS_ACCESS_VIOLATION;
        guest_read(&absolute,address,sizeof(absolute));
        if (absolute.Owner || absolute.Group) return STATUS_NOT_SUPPORTED;
        dacl=(uintptr_t)absolute.Dacl;
        sacl=(uintptr_t)absolute.Sacl;
    }
    if ((sd.Control&SE_SACL_PRESENT) && sacl) {
        NTSTATUS status=guest_object_acl(sacl,TRUE,reopen);
        if (status) return status;
    }
    if (!dacl) return reopen ? STATUS_NOT_SUPPORTED : STATUS_SUCCESS;
    return guest_object_acl(dacl,FALSE,reopen);
}

/* As for the compact named synchronization objects, the only namespace
 * rooted in a handle is the guest's validated BaseNamedObjects directory. */
static NTSTATUS read_section_name(uintptr_t attributes,BOOL creating,struct guest_section_name *name)
{
    name->chars=name->flags=name->known_prefix=0;
    if (!attributes) return creating ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
    OBJECT_ATTRIBUTES attr;
    if (!guest_can_access(attributes,sizeof(attr),READ)) return STATUS_ACCESS_VIOLATION;
    guest_read(&attr,attributes,sizeof(attr));
    if (attr.Length!=sizeof(attr)) return STATUS_INVALID_PARAMETER;
    if (attr.SecurityDescriptor) {
        if (!creating) return STATUS_NOT_SUPPORTED;
        NTSTATUS status=validate_guest_object_descriptor((uintptr_t)attr.SecurityDescriptor,attr.ObjectName!=NULL);
        if (status) return status;
    }
    if (attr.SecurityQualityOfService ||
        (attr.Attributes & ~(OBJ_INHERIT|OBJ_CASE_INSENSITIVE|(creating ? OBJ_OPENIF : 0))))
        return STATUS_NOT_SUPPORTED;
    name->flags=attr.Attributes;
    if (!attr.ObjectName) return creating && !attr.RootDirectory ? STATUS_SUCCESS : STATUS_OBJECT_NAME_INVALID;
    UNICODE_STRING text;
    if (!guest_can_access((uintptr_t)attr.ObjectName,sizeof(text),READ)) return STATUS_ACCESS_VIOLATION;
    guest_read(&text,(uintptr_t)attr.ObjectName,sizeof(text));
    if (!text.Length || text.Length%sizeof(WCHAR) || text.Length>text.MaximumLength ||
        text.Length>sizeof(name->text)) return STATUS_OBJECT_NAME_INVALID;
    if (!guest_can_access((uintptr_t)text.Buffer,text.Length,READ)) return STATUS_ACCESS_VIOLATION;
    guest_read(name->text,(uintptr_t)text.Buffer,text.Length);
    unsigned chars=text.Length/sizeof(WCHAR), start=0;
    BOOL insensitive=!!(attr.Attributes&OBJ_CASE_INSENSITIVE);
    if (attr.RootDirectory) {
        NTSTATUS status=validate_guest_section_directory((uintptr_t)attr.RootDirectory,creating);
        if (status) return status;
    } else {
        const WCHAR *dirs[]={known_dlls,known_dlls32};
        const unsigned lengths[]={ARRAY_SIZE(known_dlls)-1,ARRAY_SIZE(known_dlls32)-1};
        for (unsigned i=0;i<ARRAY_SIZE(dirs);i++) {
            const unsigned n=lengths[i];
            if (chars==n-1 && section_name_equal(name->text,dirs[i],n-1,insensitive))
                return STATUS_OBJECT_TYPE_MISMATCH;
            if (chars<n || !section_name_equal(name->text,dirs[i],n,insensitive)) continue;
            if (creating) return STATUS_ACCESS_DENIED;
            if (chars==n) return STATUS_OBJECT_NAME_INVALID;
            /* Keep the directory in the key so BaseNamedObjects and both
             * system architectures have distinct section namespaces. */
            name->chars=chars;
            name->known_prefix=n;
            return STATUS_SUCCESS;
        }
        static const WCHAR base[]=L"\\BaseNamedObjects\\";
        start=ARRAY_SIZE(base)-1;
        if (chars<=start || !section_name_equal(name->text,base,start,insensitive))
            return STATUS_OBJECT_PATH_NOT_FOUND;
    }
    static const WCHAR local[]=L"Local\\";
    if (chars-start>=ARRAY_SIZE(local)-1 &&
        section_name_equal(name->text+start,local,ARRAY_SIZE(local)-1,insensitive))
        start+=ARRAY_SIZE(local)-1;
    if (start==chars) return STATUS_OBJECT_NAME_INVALID;
    for (unsigned i=start;i<chars;i++) {
        WCHAR ch=name->text[i];
        if (!ch || ch=='\\' || ch=='/') return STATUS_OBJECT_NAME_INVALID;
        name->text[i-start]=ch;
    }
    name->chars=chars-start;
    return STATUS_SUCCESS;
}

static struct guest_section *find_named_section(const struct guest_section_name *name)
{
    if (!name->chars) return NULL;
    for (struct guest_section *section=guest_sections;section;section=section->next)
        if (section->chars==name->chars &&
            section_name_equal(section->name,name->text,name->chars,!!(name->flags&OBJ_CASE_INSENSITIVE)))
            return section;
    return NULL;
}

/* Page-backed launch mappings can be handed to a child in another
 * Wasm address space. The broker retains the range only while the source
 * handle or view is live. A final release retires the broker's frame view. */
/* Caller owns the mapping writer lease and checked the output address. */
static void register_section_handle(struct guest_section_handle *entry)
{
    struct guest_section *section=entry->section;
    if (!section->mapping && !section->image_size) {
        unsigned info[4]={entry->access,section->protection,section->attributes,entry->flags};
        broker_section(0,entry->handle,section->frames,section->size,info);
    }
}

static NTSTATUS install_section_handle(struct guest_section *section,unsigned access,unsigned flags,uint64_t handle)
{
    struct guest_section_handle *entry=vm_frames(PAGE);
    if (!entry) return STATUS_NO_MEMORY;
    *entry=(struct guest_section_handle){guest_section_handles,section,handle,access,flags};
    uint64_t serial=(handle&GUEST_SECTION_MASK)>>2;
    if (serial<=LOCAL_SECTION_LIMIT && serial>section_serial) section_serial=serial;
    guest_section_handles=entry;
    if (!section->handles && ++section_objects>max_section_objects) max_section_objects=section_objects;
    if (++section_handles>max_section_handles) max_section_handles=section_handles;
    ++section->handles;
    ++section->refs;
    register_section_handle(entry);
    return STATUS_SUCCESS;
}

static NTSTATUS publish_section_handle(struct guest_section *section,unsigned access,unsigned attrs,uintptr_t output)
{
    if (section_serial>=LOCAL_SECTION_LIMIT) return STATUS_NO_MEMORY;
    uint64_t handle=GUEST_SECTION_TAG | ((section_serial+1)<<2);
    NTSTATUS status=install_section_handle(section,access,(attrs&OBJ_INHERIT) ? HANDLE_FLAG_INHERIT : 0,handle);
    if (status) return status;
    guest_write(output,&handle,sizeof(handle));
    return STATUS_SUCCESS;
}

void release_guest_section(struct guest_section *section)
{
    if (--section->refs) return;
    if (section->mapping) browser_file_mapping(section->mapping,FILE_MAP_RELEASE,NULL,0,0);
    else if (section->frames && !section->image_size) {
        unsigned info[4]={0};
        broker_section(0,0,section->frames,section->size,info);
    }
    if (section->frames) vm_release_frames(section->frames,section->size);
    vm_close_image(section->pages);
    vm_release_frames(section,PAGE);
}

/* Caller owns the mapping writer lease and checked rights/offset/size. */
static NTSTATUS attach_section_view(struct guest_section *section, uintptr_t *base,
                                    size_t offset, size_t size, ULONG flags,
                                    unsigned prot, BOOL dib_owned)
{
    struct guest_section_view *link=vm_frames(PAGE);
    if (!link) return STATUS_NO_MEMORY;
    struct file_view *view;
    NTSTATUS status=map_view(&view,(void *)*base,size,flags,SEC_COMMIT|prot,0,0,granularity_mask);
    if (!status) {
        uintptr_t address=(uintptr_t)view->base;
        if (vm_attach_frames(address,(char *)section->frames+offset,size)) {
            set_view_page_vprot(view,view->base,size,prot|VPROT_COMMITTED);
            ++section->refs;
            *link=(struct guest_section_view){guest_section_views,section,view,dib_owned,offset};
            guest_section_views=link;
            *base=address;
            return STATUS_SUCCESS;
        }
        delete_view(view);
        status=STATUS_NO_MEMORY;
    }
    vm_release_frames(link,PAGE);
    return status;
}

static struct guest_section_handle *lookup_guest_section(uint64_t handle)
{
    struct guest_section_handle *entry=guest_section_handles;
    while (entry && entry->handle!=handle) entry=entry->next;
    return entry;
}

static uint32_t copy_guest_section(unsigned handle);
static uint32_t remove_section_handle(uint64_t handle,BOOL notify);

/* DUPLICATE_CLOSE_SOURCE can be requested by a different guest process.
 * Only the owner edits this table. Release the handle reference without
 * disturbing mappings that outlive it, including a pending duplicate. */
static void reap_section_handles(void)
{
    unsigned handles[4];
    if (!broker_section_closures(NULL)) return;
    begin_mapping();
    while (broker_section_closures(handles))
        for (unsigned i=0;i<4 && handles[i];i++) remove_section_handle(handles[i],FALSE);
    end_mapping();
}

static struct guest_section_handle *find_guest_section(uint64_t handle)
{
    reap_section_handles();
    struct guest_section_handle *entry=lookup_guest_section(handle);
    if (!entry && (handle&~GUEST_SECTION_MASK)==GUEST_SECTION_TAG && (handle&REMOTE_SECTION_BIT)) {
        begin_mapping();
        if (!lookup_guest_section(handle)) copy_guest_section(handle);
        end_mapping();
        entry=lookup_guest_section(handle);
    }
    return entry;
}

uint32_t guest_section_name(uint64_t handle,uint16_t *name,unsigned *chars)
{
    struct guest_section_handle *entry=find_guest_section(handle);
    if (!entry) return STATUS_INVALID_HANDLE;
    *chars=entry->section->chars;
    memcpy(name,entry->section->name,*chars*sizeof(WCHAR));
    return STATUS_SUCCESS;
}

uint32_t guest_section_object(uint64_t handle,unsigned klass,unsigned *values)
{
    struct guest_section_handle *entry=find_guest_section(handle);
    if (!entry) return STATUS_INVALID_HANDLE;
    if (klass==ObjectBasicInformation) {
        values[0]=entry->access;
        values[1]=entry->section->handles;
        values[2]=entry->section->refs;
        values[3]=(entry->flags&HANDLE_FLAG_INHERIT ? OBJ_INHERIT : 0) |
                  (entry->flags&HANDLE_FLAG_PROTECT_FROM_CLOSE ? OBJ_PROTECT_CLOSE : 0);
    } else {
        values[0]=section_objects;
        values[1]=section_handles;
        values[2]=max_section_objects;
        values[3]=max_section_handles;
    }
    return STATUS_SUCCESS;
}

/* Wine ntdll/unix/virtual.c NtQuerySection, using the local section
 * table in place of get_mapping_info. Handles can have reduced rights. */
uint32_t query_guest_section(uint64_t handle,unsigned klass,uintptr_t output,size_t size,uintptr_t returned)
{
    if (klass!=SectionBasicInformation && klass!=SectionImageInformation) return STATUS_NOT_IMPLEMENTED;
    size_t required=klass==SectionBasicInformation ? sizeof(SECTION_BASIC_INFORMATION) : sizeof(SECTION_IMAGE_INFORMATION);
    if (size<required) return STATUS_INFO_LENGTH_MISMATCH;
    if (!guest_can_access(output,required,WRITE) ||
        (returned && !guest_can_access(returned,sizeof(required),WRITE))) return STATUS_ACCESS_VIOLATION;
    struct guest_section_handle *entry=find_guest_section(handle);
    if (!entry) return STATUS_INVALID_HANDLE;
    if (!(entry->access&SECTION_QUERY)) return STATUS_ACCESS_DENIED;
    struct guest_section *section=entry->section;
    if (klass==SectionImageInformation)
        return section->image_size ? STATUS_NOT_IMPLEMENTED : STATUS_SECTION_NOT_IMAGE;
    SECTION_BASIC_INFORMATION info={0};
    info.Attributes=section->attributes;
    info.Size.QuadPart=section->image_size ? section->image_size : section->size;
    guest_write(output,&info,required);
    if (returned) guest_write(returned,&required,sizeof(required));
    return STATUS_SUCCESS;
}

uint32_t guest_section_flags(uint64_t handle,unsigned argument,uintptr_t reply)
{
    unsigned op,mask=argument&3;
    if (!guest_can_access(reply,4,READ) || !guest_can_access(reply+4,4,WRITE)) return STATUS_ACCESS_VIOLATION;
    guest_read(&op,reply,4);
    if (op!=RPC_GET_HANDLE_FLAGS) return STATUS_OBJECT_TYPE_MISMATCH;
    if (mask) begin_mapping();
    NTSTATUS status=STATUS_INVALID_HANDLE;
    struct guest_section_handle *entry=find_guest_section(handle);
    if (entry) {
        if (!guest_can_access(reply+4,4,WRITE)) status=STATUS_ACCESS_VIOLATION;
        else {
            guest_write(reply+4,&entry->flags,4);
            if (mask) {
                entry->flags=(entry->flags&~mask)|((argument>>16)&mask);
                register_section_handle(entry);
            }
            status=STATUS_SUCCESS;
        }
    }
    if (mask) end_mapping();
    return status;
}

uint32_t duplicate_guest_section(uint64_t handle, uintptr_t output, unsigned access,unsigned attrs,unsigned options)
{
    begin_mapping();
    struct guest_section_handle *entry=find_guest_section(handle);
    NTSTATUS status;
    if (!guest_can_access(output,8,WRITE)) status=STATUS_ACCESS_VIOLATION;
    else if (!entry) status=STATUS_INVALID_HANDLE;
    else if (!(options & DUPLICATE_SAME_ACCESS) && (access & ~entry->access)) status=STATUS_ACCESS_DENIED;
    else status=publish_section_handle(entry->section,
                                      (options & DUPLICATE_SAME_ACCESS) ? entry->access : access,attrs,output);
    if (options&DUPLICATE_CLOSE_SOURCE) close_guest_section(handle);
    end_mapping();
    return status;
}

static uint32_t copy_guest_section(unsigned handle)
{
    unsigned info[4]={0};
    begin_mapping();
    NTSTATUS status=broker_section(UINT32_MAX,handle,NULL,0,info);
    if (status) goto done;
    size_t size=info[0]|((uint64_t)info[1]<<32);
    if (!size || size>=VA_LIMIT || (size&(PAGE-1))) { status=STATUS_INVALID_PARAMETER; goto done; }
    if (lookup_guest_section(handle)) { status=STATUS_OBJECT_NAME_COLLISION; goto done; }
    struct guest_section *section=vm_frames(PAGE);
    if (!section) { status=STATUS_NO_MEMORY; goto done; }
    void *frames=vm_frames(size);
    if (!frames) { vm_release_frames(section,PAGE); status=STATUS_NO_MEMORY; goto done; }
    status=broker_section(UINT32_MAX,handle,frames,size,info);
    if (!status) {
        *section=(struct guest_section){.frames=frames,.size=size,.protection=info[2],.attributes=info[3]};
        status=install_section_handle(section,info[1],info[0]&3u,handle);
        if (status) broker_section(0,0,frames,size,info);
    }
    if (status) {
        vm_release_frames(frames,size);
        vm_release_frames(section,PAGE);
    }
done:
    end_mapping();
    return status;
}

/* The broker populated the child's own namespace from its inheritance list.
 * Preserve numeric IDs even when that list is sparse or out of order. */
__attribute__((export_name("inheritSection"))) unsigned inherit_section(unsigned handle,unsigned flags)
{
    if ((handle&~GUEST_SECTION_MASK)!=GUEST_SECTION_TAG || !(flags&HANDLE_FLAG_INHERIT) ||
        (flags&~(HANDLE_FLAG_INHERIT|HANDLE_FLAG_PROTECT_FROM_CLOSE))) return STATUS_INVALID_PARAMETER;
    return copy_guest_section(handle);
}

static NTSTATUS open_known_dll_section(uintptr_t output,unsigned access,struct guest_section_name *name);

uint32_t open_guest_section(uintptr_t output,uint32_t access,uintptr_t attributes)
{
    reap_section_handles();
    if (access & ~(SECTION_ALL_ACCESS|MAXIMUM_ALLOWED)) return STATUS_ACCESS_DENIED;
    if (access&MAXIMUM_ALLOWED) access=SECTION_ALL_ACCESS;
    struct guest_section_name name;
    NTSTATUS status=read_section_name(attributes,FALSE,&name);
    if (status) return status;
    begin_mapping();
    if (!guest_can_access(output,8,WRITE)) status=STATUS_ACCESS_VIOLATION;
    else if (name.known_prefix) status=open_known_dll_section(output,access,&name);
    else {
        struct guest_section *section=find_named_section(&name);
        status=section ? publish_section_handle(section,access,name.flags,output) : STATUS_OBJECT_NAME_NOT_FOUND;
    }
    end_mapping();
    return status;
}

/* NtCreateSection(SEC_IMAGE) does not import or initialize a module.
 * CLR uses it to inspect IL-only PE32 assemblies from a 64-bit process.
 * SizeOfHeaders and SizeOfImage share their offsets in both PE formats. */
static NTSTATUS section_image_layout(struct guest_section *section,const BYTE *data,SIZE_T available,SIZE_T length)
{
    const IMAGE_DOS_HEADER *dos=(const void *)data;
    if (available<sizeof(*dos) || dos->e_magic!=IMAGE_DOS_SIGNATURE || dos->e_lfanew<0 ||
        (SIZE_T)dos->e_lfanew>available-sizeof(DWORD)-sizeof(IMAGE_FILE_HEADER)) return STATUS_INVALID_IMAGE_FORMAT;
    const IMAGE_NT_HEADERS32 *nt=(const void *)(data+dos->e_lfanew);
    SIZE_T opt=(SIZE_T)dos->e_lfanew+offsetof(IMAGE_NT_HEADERS32,OptionalHeader);
    if (nt->Signature!=IMAGE_NT_SIGNATURE || nt->FileHeader.SizeOfOptionalHeader>available-opt ||
        nt->FileHeader.SizeOfOptionalHeader<offsetof(IMAGE_OPTIONAL_HEADER32,CheckSum) ||
        (nt->OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR32_MAGIC &&
         nt->OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC)) return STATUS_INVALID_IMAGE_FORMAT;
    SIZE_T table=opt+nt->FileHeader.SizeOfOptionalHeader;
    DWORD headers=nt->OptionalHeader.SizeOfHeaders,size=nt->OptionalHeader.SizeOfImage;
    if (!size || headers>size || headers>available || headers<table ||
        !nt->FileHeader.NumberOfSections ||
        nt->FileHeader.NumberOfSections>(headers-table)/sizeof(IMAGE_SECTION_HEADER))
        return STATUS_INVALID_IMAGE_FORMAT;
    const IMAGE_SECTION_HEADER *sections=(const void *)(data+table);
    for (unsigned i=0;i<nt->FileHeader.NumberOfSections;i++) {
        const IMAGE_SECTION_HEADER *s=sections+i;
        DWORD span=s->Misc.VirtualSize ? s->Misc.VirtualSize : s->SizeOfRawData;
        if ((s->VirtualAddress&page_mask) || s->VirtualAddress>size || span>size-s->VirtualAddress ||
            (s->SizeOfRawData && s->PointerToRawData && (s->PointerToRawData>length ||
             s->SizeOfRawData>length-s->PointerToRawData))) return STATUS_INVALID_IMAGE_FORMAT;
    }
    section->image_size=ROUND_SIZE(0,size,page_mask);
    section->headers=headers;
    section->file_length=length;
    return STATUS_SUCCESS;
}

/* Use the original PE bytes, not a copy of the loaded image with its IAT
 * and relocations applied. This path never opens a host or guest file. */
static NTSTATUS open_known_dll_section(uintptr_t output,unsigned access,struct guest_section_name *name)
{
    const WCHAR *leaf=name->text+name->known_prefix;
    const unsigned chars=name->chars-name->known_prefix;
    const BOOL insensitive=!!(name->flags&OBJ_CASE_INSENSITIVE);
    const BOOL i386=name->known_prefix==ARRAY_SIZE(known_dlls32)-1;
    const unsigned length=browser_known_dll_image(leaf,chars,insensitive,i386,NULL,0);
    if (!length) return STATUS_OBJECT_NAME_NOT_FOUND;
    /* Spelling has already been checked against the system directory. */
    name->flags|=OBJ_CASE_INSENSITIVE;
    struct guest_section *section=find_named_section(name);
    if (section) return publish_section_handle(section,access,name->flags,output);
    section=vm_frames(PAGE);
    if (!section) return STATUS_NO_MEMORY;
    const SIZE_T size=ROUND_SIZE(0,(SIZE_T)length,page_mask);
    *section=(struct guest_section){.frames=vm_frames(size),.size=size,.chars=name->chars,
                                    .protection=PAGE_EXECUTE,.attributes=SEC_IMAGE|SEC_FILE};
    NTSTATUS status=STATUS_NO_MEMORY;
    if (section->frames) {
        status=STATUS_INVALID_IMAGE_FORMAT;
        if (browser_known_dll_image(leaf,chars,insensitive,i386,section->frames,length)==length)
            status=section_image_layout(section,section->frames,length,length);
        if (!status) status=publish_section_handle(section,access,name->flags,output);
    }
    if (status) {
        if (section->frames) vm_release_frames(section->frames,size);
        vm_release_frames(section,PAGE);
    } else {
        memcpy(section->name,name->text,name->chars*sizeof(WCHAR));
        section->next=guest_sections;
        guest_sections=section;
    }
    return status;
}

static NTSTATUS attach_image_section(struct guest_section *section,uintptr_t *base,ULONG flags);


static uint32_t create_section_impl(uintptr_t output, uint32_t access, uintptr_t attributes,
                                    uintptr_t maximum, uint32_t protect, uint32_t flags, uint64_t file,
                                    uint64_t length, struct guest_section **owner)
{
    BOOL image=flags==SEC_IMAGE || flags==SEC_IMAGE_NO_EXECUTE;
    if (image) {
        if (!file || (protect!=PAGE_READONLY && !(flags==SEC_IMAGE && protect==PAGE_EXECUTE)))
            return STATUS_INVALID_PARAMETER;
    } else if (flags!=SEC_COMMIT || (protect!=PAGE_READONLY && protect!=PAGE_READWRITE))
        return STATUS_NOT_SUPPORTED;
    if (access & ~SECTION_ALL_ACCESS) return STATUS_ACCESS_DENIED;
    if (!guest_can_access(output,8,WRITE) ||
        (!owner && (!file || maximum) && !guest_can_access(maximum,8,READ))) return STATUS_ACCESS_VIOLATION;
    struct guest_section_name name;
    NTSTATUS status=read_section_name(attributes,TRUE,&name);
    if (status) return status;
    if (maximum) guest_read(&length,maximum,8);
    if (file) {
        if ((file & ~GUEST_SECTION_MASK)!=UINT64_C(0x40000001)) return STATUS_INVALID_HANDLE;
        uint64_t file_size;
        NTSTATUS status=browser_file_information((unsigned)file,3,&file_size);
        if (status) return status;
        if (!length) length=file_size;
        if (!length) return STATUS_MAPPED_FILE_SIZE_ZERO;
        if (length>file_size && protect!=PAGE_READWRITE) return STATUS_SECTION_TOO_BIG;
    }
    if (!length || length>=VA_LIMIT) return STATUS_INVALID_PARAMETER;
    size_t size=ROUND_SIZE(0,length,page_mask);
    begin_mapping();
    if (!guest_can_access(output,8,WRITE)) {
        end_mapping();
        return STATUS_ACCESS_VIOLATION;
    }
    struct guest_section *section=find_named_section(&name);
    if (section) {
        status=STATUS_OBJECT_NAME_COLLISION;
        if (name.flags&OBJ_OPENIF) {
            status=publish_section_handle(section,access,name.flags,output);
            if (!status) status=STATUS_OBJECT_NAME_EXISTS;
        }
        end_mapping();
        return status;
    }
    section=section_serial < LOCAL_SECTION_LIMIT ? vm_frames(PAGE) : NULL;
    if (!section) {
        end_mapping();
        return STATUS_NO_MEMORY;
    }
    /* SEC_IMAGE can outlive the file handle. Keep a stable file snapshot
     * in the broker and just the validated headers in the process. The
     * normal section path remains available to synchronous providers. */
    if (image) {
        unsigned handle=0, headers=0;
        end_mapping();
        status=vm_capture_image((unsigned)file,length,flags==SEC_IMAGE && protect==PAGE_EXECUTE,&handle,&headers);
        begin_mapping();
        if (handle) {
            section->pages=vm_adopt_image(handle);
            if (!section->pages) status=STATUS_NO_MEMORY;
            else if (headers<sizeof(IMAGE_DOS_HEADER) || headers>length) status=STATUS_INVALID_IMAGE_FORMAT;
            else size=ROUND_SIZE(0,headers,page_mask);
        }
        if (status) {
            vm_close_image(section->pages);
            vm_release_frames(section,PAGE);
            end_mapping();
            return status;
        }
    }
    void *frames=vm_frames(size);
    if (!frames) {
        vm_close_image(section->pages);
        vm_release_frames(section,PAGE);
        end_mapping();
        return STATUS_NO_MEMORY;
    }
    section->image_size=0;
    section->mapping=0;
    section->no_execute=flags==SEC_IMAGE_NO_EXECUTE;
    if (file) {
        /* Host reads release the worker's reader lease. Keep the allocated
         * frames private until the copy has succeeded and the writer can
         * publish both the section handle and its output atomically. */
        if (section->pages) {
            vm_read_image(section->pages,0,frames,min(length,size));
            status=section_image_layout(section,frames,min(length,size),length);
        } else {
            end_mapping();
            if (protect==PAGE_READWRITE) {
                unsigned result=browser_file_mapping((unsigned)file,FILE_MAP_BEGIN,frames,length,0);
                if (result>=0x80000000u) status=result;
                else if (!result) status=STATUS_INVALID_HANDLE;
                else {
                    section->mapping=result;
                    section->file_length=length;
                }
            } else status=browser_read_file_section((unsigned)file,frames,length,flags==SEC_IMAGE && protect==PAGE_EXECUTE);
            begin_mapping();
            if (!status && image) status=section_image_layout(section,frames,length,length);
        }
        if (!status && !guest_can_access(output,8,WRITE)) status=STATUS_ACCESS_VIOLATION;
        if (!status && section_serial>=LOCAL_SECTION_LIMIT) status=STATUS_NO_MEMORY;
        if (!status) {
            struct guest_section *existing=find_named_section(&name);
            if (existing) {
                status=STATUS_OBJECT_NAME_COLLISION;
                if (name.flags&OBJ_OPENIF) {
                    status=publish_section_handle(existing,access,name.flags,output);
                    if (!status) status=STATUS_OBJECT_NAME_EXISTS;
                }
            }
        }
        if (status) {
            if (section->mapping) browser_file_mapping(section->mapping,FILE_MAP_RELEASE,NULL,0,0);
            vm_close_image(section->pages);
            vm_release_frames(frames,size);
            vm_release_frames(section,PAGE);
            end_mapping();
            return status;
        }
    }
    section->frames=frames;
    section->size=size;
    section->refs=section->handles=0;
    section->heap_base=section->heap_size=0;
    section->protection=protect;
    section->attributes=file ? SEC_FILE|(flags&SEC_IMAGE) : flags;
    section->chars=name.chars;
    status=publish_section_handle(section,access,name.flags,output);
    if (status) {
        if (section->mapping) browser_file_mapping(section->mapping,FILE_MAP_RELEASE,NULL,0,0);
        vm_close_image(section->pages);
        vm_release_frames(frames,size);
        vm_release_frames(section,PAGE);
    } else if (owner) {
        ++section->refs;
        *owner=section;
    } else if (name.chars) {
        memcpy(section->name,name.text,name.chars*sizeof(WCHAR));
        section->next=guest_sections;
        guest_sections=section;
    }
    end_mapping();
    return status;
}

uint32_t create_guest_section(uintptr_t output, uint32_t access, uintptr_t attributes,
                              uintptr_t maximum, uint32_t protect, uint32_t flags, uint64_t file)
{
    reap_section_handles();
    return create_section_impl(output,access,attributes,maximum,protect,flags,file,0,NULL);
}

/* Only used while holding the mapping lease. The compositor snapshots
 * the bytes before publishing anything to the browser. */
const void *composition_section_range(const struct guest_section *section, size_t offset, size_t length)
{
    if (!section || offset>section->size || length>section->size-offset) return NULL;
    return (const char *)section->frames+offset;
}

uint32_t create_composition_section(uintptr_t output, uint64_t length, struct guest_section **owner)
{
    return create_section_impl(output,SECTION_MAP_READ|SECTION_MAP_WRITE|SECTION_QUERY,0,
                               0,PAGE_READWRITE,SEC_COMMIT,0,length,owner);
}

uint32_t map_guest_section(uint64_t handle, uint64_t process, uintptr_t address, uint64_t zero_bits,
                           uint64_t commit, uintptr_t offset_arg, uintptr_t size_arg, uint32_t inherit,
                           uint32_t flags, uint32_t protect)
{
    if (process != UINT64_MAX) return STATUS_INVALID_HANDLE;
    if (zero_bits || (flags & ~MEM_TOP_DOWN) || (inherit!=ViewUnmap && inherit!=ViewShare))
        return STATUS_NOT_SUPPORTED;
    begin_mapping();
    NTSTATUS status=STATUS_SUCCESS;
    if (!guest_can_access(address,8,READ|WRITE) || !guest_can_access(size_arg,8,READ|WRITE) ||
        (offset_arg && !guest_can_access(offset_arg,8,READ|WRITE))) {
        status=STATUS_ACCESS_VIOLATION;
        goto done;
    }
    uintptr_t base;
    size_t size, offset=0;
    guest_read(&base,address,8);
    guest_read(&size,size_arg,8);
    if (offset_arg) guest_read(&offset,offset_arg,8);
    struct guest_section_handle *entry=find_guest_section(handle);
    if (!entry) {
        status=STATUS_INVALID_HANDLE;
        goto done;
    }
    struct guest_section *section=entry->section;
    if (section->image_size) {
        if (!section->no_execute && guest_system_images_only()) { status=STATUS_INVALID_IMAGE_HASH; goto done; }
        if (!(entry->access&SECTION_MAP_READ)) { status=STATUS_ACCESS_DENIED; goto done; }
        if (offset || size>section->image_size || commit>section->image_size) {
            status=STATUS_INVALID_VIEW_SIZE;
            goto done;
        }
        if (base&granularity_mask) { status=STATUS_MAPPED_ALIGNMENT; goto done; }
        status=attach_image_section(section,&base,flags);
        if (!status) {
            guest_write(address,&base,8);
            guest_write(size_arg,&section->image_size,8);
        }
        goto done;
    }
    if (protect!=PAGE_READONLY && protect!=PAGE_READWRITE) { status=STATUS_NOT_SUPPORTED; goto done; }

    unsigned required=protect==PAGE_READWRITE ? SECTION_MAP_WRITE : SECTION_MAP_READ;
    if (!(entry->access & required) || (protect==PAGE_READWRITE && section->protection!=PAGE_READWRITE)) {
        status=STATUS_ACCESS_DENIED;
        goto done;
    }
    if ((base&granularity_mask) || (offset&granularity_mask)) {
        status=STATUS_MAPPED_ALIGNMENT;
        goto done;
    }
    if (offset>=section->size || size>section->size-offset) {
        status=STATUS_INVALID_VIEW_SIZE;
        goto done;
    }
    size=size ? ROUND_SIZE(0,size,page_mask) : section->size-offset;
    if (commit>size) {
        status=STATUS_INVALID_PARAMETER;
        goto done;
    }
    unsigned prot=VPROT_READ | (protect==PAGE_READWRITE ? VPROT_WRITE : 0);
    status=attach_section_view(section,&base,offset,size,flags,prot,FALSE);
    if (!status) {
        guest_write(address,&base,8);
        guest_write(size_arg,&size,8);
    }
done:
    end_mapping();
    return status;
}

/* View-only flags. Neither the process stack nor Wine's own allocations
 * originate in the PE NtAllocateVirtualMemory entry point. */
#define EXECUTE_VPROT_GUEST_ALLOC 0x2000
#define EXECUTE_VPROT_HEAP_IN_USE 0x4000

uintptr_t claim_borrowed_heap(uintptr_t base, uintptr_t size)
{
    /* Wine uses allocation-granularity addresses for heap block offsets and
     * rounds initial commit to 0x400 pointer slots. */
    const uintptr_t commit_alignment=0x400*sizeof(void *);
    if (!base || (base&granularity_mask)) return 0;
    begin_mapping();
    uintptr_t claimed=0;
    struct file_view *view=find_view((void *)base,1);
    if (view && view->base==(void *)base && is_view_valloc(view) &&
        (view->protect&EXECUTE_VPROT_GUEST_ALLOC) && !(view->protect&EXECUTE_VPROT_HEAP_IN_USE)) {
        uintptr_t extent=size ? size : view->size;
        if (extent==view->size && extent>=commit_alignment && extent<=0xffff0000 &&
            !(extent&(commit_alignment-1)) && guest_can_access(base,extent,READ|WRITE)) {
            view->protect|=EXECUTE_VPROT_HEAP_IN_USE;
            claimed=extent;
        }
    }
    for (struct guest_section_view *link=guest_section_views;link;link=link->next) {
        if ((uintptr_t)link->view->base!=base) continue;
        struct guest_section *section=link->section;
        const uintptr_t extent=size ? size : link->view->size;
        if (!link->dib_owned && !section->heap_base && section->protection==PAGE_READWRITE &&
            extent>=commit_alignment && extent<=0xffff0000 && !(extent&(commit_alignment-1)) &&
            extent<=link->view->size && guest_can_access(base,extent,READ|WRITE)) {
            section->heap_base=base;
            section->heap_size=extent;
            claimed=extent;
        }
        break;
    }
    end_mapping();
    return claimed;
}

void release_borrowed_heap(uintptr_t base)
{
    if (!base) return;
    begin_mapping();
    struct file_view *view=find_view((void *)base,1);
    if (view && view->base==(void *)base) view->protect&=~EXECUTE_VPROT_HEAP_IN_USE;
    for (struct guest_section_view *link=guest_section_views;link;link=link->next) {
        if ((uintptr_t)link->view->base!=base) continue;
        if (link->section->heap_base==base) link->section->heap_base=link->section->heap_size=0;
        break;
    }
    end_mapping();
}

/* Caller holds the mapping writer lease. Heap ranges are page aligned. */
static BOOL overlaps_borrowed_heap(uintptr_t address,size_t size)
{
    if (!size || address>=VA_LIMIT || size>VA_LIMIT-address) return FALSE;
    const struct file_view *view=find_view((void *)address,1);
    if (view && (view->protect&EXECUTE_VPROT_HEAP_IN_USE)) return TRUE;
    for (const struct guest_section_view *link=guest_section_views;link;link=link->next) {
        const struct guest_section *section=link->section;
        if (section->heap_base==(uintptr_t)link->view->base &&
            address<section->heap_base+section->heap_size && section->heap_base<address+size)
            return TRUE;
    }
    return FALSE;
}

/* The caller owns a heap's borrowed view and can unmap it again once the
 * heap is destroyed. A selected bitmap likewise retains its DIB view. */
static NTSTATUS detach_section_view(uintptr_t address, BOOL dib_owned, ULONG flags)
{
    struct guest_section_view **slot=&guest_section_views;
    for (; *slot; slot=&(*slot)->next) {
        struct guest_section_view *view=*slot;
        uintptr_t base=(uintptr_t)view->view->base;
        if (view->dib_owned==dib_owned && (dib_owned ? address==base :
            address>=base && address-base<view->view->size)) break;
    }
    struct guest_section_view *link=*slot;
    if (!link) return STATUS_NOT_MAPPED_VIEW;
    /* Existing section views are ordinary mappings. Only a view that
     * replaced a placeholder can be converted back to one. */
    if (flags & MEM_PRESERVE_PLACEHOLDER) return STATUS_INVALID_PARAMETER_2;
    if (link->section->heap_base==(uintptr_t)link->view->base) return STATUS_ACCESS_DENIED;
    *slot=link->next;
    if (link->section->mapping) {
        struct guest_section *section=link->section;
        size_t length=min(section->file_length-link->offset,link->view->size);
        browser_file_mapping(section->mapping,FILE_MAP_DETACH,(char *)section->frames+link->offset,length,link->offset);
    }
    delete_view(link->view); /* reset_page_vprot releases private pages or detaches shared frames. */
    release_guest_section(link->section);
    vm_release_frames(link,PAGE);
    return STATUS_SUCCESS;
}

uint32_t unmap_guest_section(uint64_t process, uintptr_t address, uint32_t flags)
{
    if (flags & ~(MEM_UNMAP_WITH_TRANSIENT_BOOST | MEM_PRESERVE_PLACEHOLDER))
        return STATUS_INVALID_PARAMETER_3;
    if (process!=UINT64_MAX) return STATUS_INVALID_HANDLE;
    begin_mapping();
    NTSTATUS status=detach_section_view(address,FALSE,flags);
    end_mapping();
    return status;
}

/* Full Wine GDI calls only with validated pixel geometry and an owned DC.
 * This is a process-local reference to writable NT section frames, never a
 * transfer of a section HANDLE or VA across process memory. */
size_t map_guest_dib_section_view(uint64_t handle, size_t offset, size_t bytes,
                                  size_t budget, uintptr_t *base, uintptr_t *bits)
{
    if (!bytes || (offset&3)) return 0;
    begin_mapping();
    size_t mapped=0;
    struct guest_section_handle *entry=find_guest_section(handle);
    if (!entry || !(entry->access&SECTION_MAP_WRITE)) goto done;
    struct guest_section *section=entry->section;
    if (section->protection!=PAGE_READWRITE ||
        offset>=section->size || bytes>section->size-offset) goto done;
    size_t aligned=offset&~(size_t)granularity_mask, delta=offset-aligned;
    size_t size=ROUND_SIZE(0,bytes+delta,page_mask);
    if (size>budget || attach_section_view(section,base,aligned,size,0,VPROT_READ|VPROT_WRITE,TRUE))
        goto done;
    *bits=*base+delta;
    mapped=size;
done:
    end_mapping();
    return mapped;
}

void unmap_guest_dib_section_view(uintptr_t base)
{
    begin_mapping();
    detach_section_view(base,TRUE,0);
    end_mapping();
}

static uint32_t remove_section_handle(uint64_t handle,BOOL notify)
{
    struct guest_section_handle **slot=&guest_section_handles;
    while (*slot && (*slot)->handle!=handle) slot=&(*slot)->next;
    struct guest_section_handle *entry=*slot;
    if (notify && entry && (entry->flags&HANDLE_FLAG_PROTECT_FROM_CLOSE)) return STATUS_HANDLE_NOT_CLOSABLE;
    if (entry) {
        struct guest_section *section=entry->section;
        if (notify && !section->mapping && !section->image_size) {
            unsigned info[4]={0};
            broker_section(0,handle,NULL,0,info);
        }
        *slot=entry->next;
        --section_handles;
        if (!--section->handles) --section_objects;
        if (!section->handles && section->chars) {
            struct guest_section **named=&guest_sections;
            while (*named!=section) named=&(*named)->next;
            *named=section->next;
        }
        /* Image views own private pages after placement. */
        if (!section->handles && section->image_size) {
            vm_release_frames(section->frames,section->size);
            section->frames=NULL;
            vm_close_image(section->pages);
            section->pages=NULL;
        }
        release_guest_section(section);
        vm_release_frames(entry,PAGE);
    }
    return entry ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
}

uint32_t close_guest_section(uint64_t handle)
{
    begin_mapping();
    find_guest_section(handle);
    const NTSTATUS status=remove_section_handle(handle,TRUE);
    end_mapping();
    return status;
}
__attribute__((export_name("mapLocaleNls"))) uintptr_t map_locale_nls(unsigned bytes)
{
    struct file_view *view;
    if (!bytes) return 0;
    size_t size = ((size_t)bytes + PAGE - 1) & ~(size_t)(PAGE - 1);
    begin_mapping();
    uintptr_t address = 0;
    if (!map_view(&view,NULL,size,0,SEC_FILE | VPROT_READ,0,0,granularity_mask)) {
        if (vm_prepare_contiguous((uintptr_t)view->base,size)) {
            address = (uintptr_t)view->base;
            for (size_t i=0;i<size;i+=PAGE) map_page(address+i,READ);
        } else delete_view(view);
    }
    end_mapping();
    return address;
}

void set_guest_nls_peb(uintptr_t peb, uintptr_t ansi, uintptr_t oem, uintptr_t cases)
{
    C_ASSERT(sizeof(NLSTABLEINFO) <= 256);
    guest_write(peb+offsetof(PEB,AnsiCodePageData),&ansi,sizeof(ansi));
    guest_write(peb+offsetof(PEB,OemCodePageData),&oem,sizeof(oem));
    guest_write(peb+offsetof(PEB,UnicodeCaseTableData),&cases,sizeof(cases));
}

/* This protection is private to views exposing subsystem data to the guest. */
#define EXECUTE_VPROT_READONLY_DATA 0x1000

/* Subsystems own the mapping lifetime. A writable view can store DC_ATTR
 * while a read-only view can publish a GDI handle table or paging fence. */
uintptr_t map_guest_data_view(size_t size, unsigned writable)
{
    if (!size || size % PAGE) return 0;
    struct file_view *view;
    const unsigned rights = VPROT_READ | (writable ? VPROT_WRITE : 0);
    uintptr_t address = 0;
    begin_mapping();
    const unsigned flags=SEC_FILE | rights | (writable ? 0 : EXECUTE_VPROT_READONLY_DATA);
    if (!map_view(&view,NULL,size,0,flags,0,0,granularity_mask)) {
        if (vm_prepare_contiguous((uintptr_t)view->base,size)) {
            address = (uintptr_t)view->base;
            set_view_page_vprot(view,view->base,size,rights | VPROT_COMMITTED);
        } else delete_view(view);
    }
    end_mapping();
    return address;
}

void discard_guest_data_view(uintptr_t address)
{
    begin_mapping();
    struct file_view *view = find_view((void *)address,PAGE);
    if (view && (uintptr_t)view->base == address) {
        vm_clear(address,view->size);
        invalidate_pages(address,address+view->size);
        delete_view(view);
    }
    end_mapping();
}

/* Wine's cached normalization views are guest-addressed and read-only, but
 * their pinned bytes are private to the core until the form is first needed. */
struct norm_blob { const unsigned char *data; size_t size; };
#include "wine-normalization.inc"

__attribute__((export_name("loadWineNormalization"))) unsigned load_wine_normalization(
    unsigned form, uintptr_t address_out, uintptr_t size_out)
{
    if (form >= ARRAY_SIZE(norm_forms) || !norm_forms[form].size)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    if (!guest_can_access(address_out,sizeof(uintptr_t),WRITE) ||
        !guest_can_access(size_out,sizeof(size_t),WRITE)) return STATUS_ACCESS_VIOLATION;
    const struct norm_blob *blob = &norm_forms[form];
    uintptr_t base = map_locale_nls(blob->size);
    if (!base) return STATUS_NO_MEMORY;
    /* map_locale_nls installs a contiguous view; write through the core's
     * backing pointer before returning its read-only address to the guest. */
    __builtin_memcpy(vm_host(base),blob->data,blob->size);
    guest_write(address_out,&base,sizeof(base));
    guest_write(size_out,&blob->size,sizeof(blob->size));
    return STATUS_SUCCESS;
}

__attribute__((export_name("discardWineNormalization"))) void discard_wine_normalization(uintptr_t address)
{
    discard_guest_data_view(address);
}

/* Protect the guest's existing code as well as new allocations. The loader
 * maps PE images separately. Anonymous sections cannot map executable views. */
static BOOL dynamic_code_change(uintptr_t address,size_t size,unsigned prot)
{
    if (!__atomic_load_n(&guest_dynamic_code_policy,__ATOMIC_ACQUIRE)) return FALSE;
    if (prot&(PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY))
        return TRUE;
    if (!(prot&(PAGE_READWRITE|PAGE_WRITECOPY)) || !address || !size ||
        address>=VA_LIMIT || size>VA_LIMIT-address) return FALSE;
    BOOL found=FALSE;
    begin_mapping();
    if (find_view((void *)address,size))
        for (uintptr_t p=address & ~(uintptr_t)(PAGE-1);p<address+size;p+=PAGE)
            if (get_page_vprot((void *)p)&VPROT_EXEC) { found=TRUE; break; }
    end_mapping();
    return found;
}

uint32_t wine_vm_call(unsigned op, uintptr_t process, uintptr_t *addr, size_t *size,
                      uintptr_t zero_bits, unsigned flags, unsigned prot, unsigned *old)
{
    if ((op==VM_PROTECT || op==VM_ALLOC) && process==UINTPTR_MAX && dynamic_code_change(*addr,*size,prot))
        return STATUS_DYNAMIC_CODE_BLOCKED;
    if (op == VM_PROTECT && (*addr & ~(uintptr_t)(PAGE - 1)) == EXECUTE_SHARED_USER_DATA &&
        prot != PAGE_READONLY) return STATUS_INVALID_PAGE_PROTECTION;
    if (op==VM_GUEST_ALLOC) {
        /* Only tag a new reservation. Committing pages in an existing one
         * must never transfer ownership of an internal Wine allocation. */
        BOOL fresh=(!*addr || (flags&MEM_RESERVE)) &&
            !(flags&~(MEM_RESERVE|MEM_COMMIT|MEM_TOP_DOWN));
        begin_mapping();
        /* Recommitting can change page protection and MEM_RESET discards data. */
        NTSTATUS status=(*addr && overlaps_borrowed_heap(*addr,*size)) ?
            STATUS_INVALID_PARAMETER : wine_vm_call(VM_ALLOC,process,addr,size,zero_bits,flags,prot,old);
        if (fresh && !status) {
            struct file_view *view=find_view((void *)*addr,1);
            if (view && view->base==(void *)*addr && is_view_valloc(view))
                view->protect|=EXECUTE_VPROT_GUEST_ALLOC;
        }
        end_mapping();
        return status;
    }
    /* Features requiring additional page-fault or host facilities are unavailable here. */
    if ((op != VM_FREE && (prot & PAGE_GUARD)) ||
        (op == VM_ALLOC && (flags & MEM_PHYSICAL))) return STATUS_NOT_SUPPORTED;
    if (op==VM_ALLOC && (flags&MEM_WRITE_WATCH) && !(flags&MEM_RESERVE)) return STATUS_INVALID_PARAMETER;
    switch (op) {
    case VM_ALLOC: return NtAllocateVirtualMemory((HANDLE)process,(void **)addr,zero_bits,size,flags,prot);
    case VM_FREE: {
        begin_mapping();
        const struct file_view *view=find_view((void *)*addr,1);
        NTSTATUS status=view && (view->protect&EXECUTE_VPROT_HEAP_IN_USE) ?
            STATUS_INVALID_PARAMETER : NtFreeVirtualMemory((HANDLE)process,(void **)addr,size,flags);
        end_mapping();
        return status;
    }
    default:
        if (process==UINTPTR_MAX && prot!=PAGE_READWRITE) {
            /* Keep borrowed heaps writable while in use. Read-only subsystem
             * data must also stay immutable without copy-on-write faults. */
            begin_mapping();
            const struct file_view *view=(prot&0xff)==PAGE_WRITECOPY ? find_view((void *)*addr,1) : NULL;
            const NTSTATUS status=overlaps_borrowed_heap(*addr,*size) ||
                (view && (view->protect & EXECUTE_VPROT_READONLY_DATA)) ?
                STATUS_INVALID_PAGE_PROTECTION : NtProtectVirtualMemory((HANDLE)process,(void **)addr,size,prot,old);
            end_mapping();
            return status;
        }
        return NtProtectVirtualMemory((HANDLE)process,(void **)addr,size,prot,old);
    }
}

static BOOL write_watch_range(uintptr_t *start,uintptr_t *end,size_t size)
{
    if (!size || !fits((void *)*start,size)) return FALSE;
    *end=(*start+size+PAGE-1)&~(uintptr_t)(PAGE-1);
    *start&=~(uintptr_t)(PAGE-1);
    const struct file_view *view=find_view((void *)*start,*end-*start);
    return view && (view->protect&VPROT_WRITEWATCH);
}

uint32_t reset_guest_write_watch(uintptr_t process,uintptr_t start,size_t size)
{
    if (process!=(uintptr_t)NtCurrentProcess()) return STATUS_INVALID_HANDLE;
    uintptr_t end;
    begin_mapping();
    NTSTATUS status=STATUS_INVALID_PARAMETER;
    if (write_watch_range(&start,&end,size)) {
        clear_guest_write_watch(start,end);
        status=STATUS_SUCCESS;
    }
    end_mapping();
    return status;
}

uint32_t query_guest_write_watch(uintptr_t process,uint32_t flags,uintptr_t start,size_t size,
                                 uintptr_t addresses,uintptr_t count,uintptr_t granularity)
{
    if (process!=(uintptr_t)NtCurrentProcess()) return STATUS_INVALID_HANDLE;
    if (flags & ~WRITE_WATCH_FLAG_RESET) return STATUS_INVALID_PARAMETER;
    uintptr_t end,limit,capacity;
    size_t found=0,buffer_size=0;
    uintptr_t local[16],*values=local;
    const ULONG page_size=PAGE;
    NTSTATUS status=STATUS_ACCESS_VIOLATION;
    begin_mapping();
    if (!addresses || !guest_can_access(count,sizeof(capacity),READ|WRITE) ||
        !guest_can_access(granularity,sizeof(page_size),WRITE)) goto done;
    guest_read(&capacity,count,sizeof(capacity));
    status=STATUS_INVALID_PARAMETER;
    if (!capacity || !write_watch_range(&start,&end,size)) goto done;
    for (limit=start;limit<end && found<capacity;limit+=PAGE)
        if (guest_write_watch_dirty(limit)) ++found;
    const size_t bytes=found*sizeof(*values);
    status=STATUS_ACCESS_VIOLATION;
    if (bytes && !guest_can_access(addresses,bytes,WRITE)) goto done;
    if (found>sizeof(local)/sizeof(*local)) {
        buffer_size=(bytes+PAGE-1)&~(size_t)(PAGE-1);
        values=vm_frames(buffer_size);
        status=STATUS_NO_MEMORY;
        if (!values) goto done;
    }
    size_t pos=0;
    for (uintptr_t va=start;va<limit;va+=PAGE)
        if (guest_write_watch_dirty(va)) values[pos++]=va;
    if (flags&WRITE_WATCH_FLAG_RESET) clear_guest_write_watch(start,limit);
    if (bytes) guest_write(addresses,values,bytes);
    guest_write(count,&found,sizeof(found));
    guest_write(granularity,&page_size,sizeof(page_size));
    status=STATUS_SUCCESS;
done:
    if (buffer_size && values) vm_release_frames(values,buffer_size);
    end_mapping();
    return status;
}

/* The browser owns resident frames. Keep the Windows working-set lock
 * as a page property so a locked range cannot subsequently be offered. */
uint32_t guest_lock_memory(uintptr_t process,uintptr_t address,uintptr_t length,unsigned flags,int lock)
{
    uintptr_t addr;
    size_t size;
    if (process!=(uintptr_t)NtCurrentProcess()) return STATUS_INVALID_HANDLE;
    if (flags!=1) return flags==2 || flags==3 ? STATUS_PRIVILEGE_NOT_HELD : STATUS_INVALID_PARAMETER;
    if (!guest_can_access(address,sizeof(addr),READ|WRITE) || !guest_can_access(length,sizeof(size),READ|WRITE))
        return STATUS_ACCESS_VIOLATION;
    guest_read(&addr,address,sizeof(addr));
    guest_read(&size,length,sizeof(size));
    if (!size || !fits((void *)addr,size)) return STATUS_INVALID_PARAMETER;
    size=(size+(addr&page_mask)+page_mask)&~(size_t)page_mask;
    addr&=~(uintptr_t)page_mask;
    if (!find_view((void *)addr,size)) return STATUS_ACCESS_VIOLATION;
    BOOL missing=FALSE;
    for (size_t i=0;i<size;i+=PAGE) {
        BYTE prot=get_page_vprot((void *)(addr+i));
        if (!(prot&VPROT_COMMITTED) || (lock && (!(prot&(VPROT_READ|VPROT_WRITE|VPROT_EXEC)) ||
            (prot&(VPROT_OFFERED|VPROT_GUARD))))) return STATUS_ACCESS_VIOLATION;
        if (!lock && !guest_page_locked(addr+i)) missing=TRUE;
    }
    for (size_t i=0;i<size;i+=PAGE) set_guest_page_lock(addr+i,lock);
    if (missing) return STATUS_NOT_LOCKED;
    guest_write(address,&addr,sizeof(addr));
    guest_write(length,&size,sizeof(size));
    return STATUS_SUCCESS;
}

uint32_t guest_flush_view(uintptr_t process,uintptr_t address,uintptr_t length,uintptr_t iosb)
{
    uintptr_t addr;
    size_t size;
    if (process!=(uintptr_t)NtCurrentProcess()) return STATUS_INVALID_HANDLE;
    if (!guest_can_access(address,sizeof(addr),READ|WRITE) || !guest_can_access(length,sizeof(size),READ|WRITE) ||
        (iosb && !guest_can_access(iosb,sizeof(IO_STATUS_BLOCK),WRITE))) return STATUS_ACCESS_VIOLATION;
    guest_read(&addr,address,sizeof(addr));
    guest_read(&size,length,sizeof(size));
    if (!fits((void *)addr,size ? size : 1)) return STATUS_INVALID_PARAMETER;
    const struct file_view *view=find_view((void *)addr,size ? size : 1);
    if (!view) return STATUS_NOT_MAPPED_VIEW;
    if (is_view_valloc(view)) return STATUS_NOT_MAPPED_DATA;
    if (!size) size=view->size-(addr-(uintptr_t)view->base);
    size=(size+(addr&page_mask)+page_mask)&~(size_t)page_mask;
    addr&=~(uintptr_t)page_mask;
    for (struct guest_section_view *link=guest_section_views;link;link=link->next) {
        if (link->view!=view || !link->section->mapping) continue;
        struct guest_section *section=link->section;
        size_t offset=link->offset+addr-(uintptr_t)view->base;
        size_t count=min(size,section->file_length-offset);
        /* Pin the frames across the provider wait. Another thread can close
         * the handle and detach the view while the mapping lease is free. */
        ++section->refs;
        end_mapping();
        NTSTATUS status=browser_file_mapping(section->mapping,FILE_MAP_SYNC,(char *)section->frames+offset,count,offset);
        begin_mapping();
        release_guest_section(section);
        if (status) return status;
        if (!guest_can_access(address,sizeof(addr),WRITE) || !guest_can_access(length,sizeof(size),WRITE) ||
            (iosb && !guest_can_access(iosb,sizeof(IO_STATUS_BLOCK),WRITE))) return STATUS_ACCESS_VIOLATION;
        break;
    }
    guest_write(address,&addr,sizeof(addr));
    guest_write(length,&size,sizeof(size));
    if (iosb) {
        IO_STATUS_BLOCK io={0};
        io.Information=size;
        guest_write(iosb,&io,sizeof(io));
    }
    return STATUS_SUCCESS;
}

unsigned wine_vm_offer(uintptr_t address, size_t size, unsigned priority)
{
    void *base = (void *)address;
    if (priority > 4 || !size || ((address | size) & page_mask) || !fits(base,size))
        return ERROR_INVALID_PARAMETER;

    struct file_view *view = find_view(base,size);
    if (!view || !is_view_valloc(view) || (view->protect & (SEC_NOCACHE|EXECUTE_VPROT_HEAP_IN_USE)))
        return ERROR_INVALID_PARAMETER;

    const BYTE writable = VPROT_COMMITTED | VPROT_READ | VPROT_WRITE;
    const BYTE offered = writable | VPROT_OFFERED;
    const BYTE expected = priority ? writable : offered;
    for (size_t offset=0; offset<size; offset+=PAGE)
        if (get_page_vprot((char *)base+offset) != expected || guest_page_locked(address+offset))
            return ERROR_INVALID_PARAMETER;

    /* The guest retains offered frames. Reclaim can restore access without
     * losing data because this backend has no pressure-driven eviction. */
    set_page_vprot(base,size,priority ? offered : writable);
    return ERROR_SUCCESS;
}

static void discard_contents(void *addr, size_t size)
{
    if (!fits(addr,size)) __builtin_trap();
    for (size_t off=0; off<size; off+=PAGE) {
        /* MEM_RESET is advisory. Offered frames remain eligible for reclaim. */
        if (get_page_vprot((char *)addr+off) & VPROT_OFFERED) continue;
        void *page = vm_host((uintptr_t)addr+off);
        if (page) __builtin_memset(page,0,PAGE);
    }
}

/* The browser supplies the file bytes. The PE headers have already been
 * bounded by the caller. Keep file offsets separate from guest addresses. */
__attribute__((import_module("browser"), import_name("readImage")))
extern void read_image(unsigned offset, void *dest, unsigned size);

struct image_source {
    const BYTE *data; /* Section snapshot, or NULL while loading from the browser. */
    SIZE_T length;
    BOOL no_execute;
    struct vm_image *pages;
};

static void copy_image(const struct image_source *file, SIZE_T offset, void *dest, SIZE_T length)
{
    if (file->pages && file->data) vm_read_image(file->pages,offset,dest,length);
    else if (file->data) __builtin_memcpy(dest,file->data+offset,length);
    else read_image(offset,dest,length);
}


static BOOL prepare_section(struct file_view *view, SIZE_T offset, SIZE_T size, SIZE_T raw)
{
    char *addr = (char *)view->base + offset;
    if ((offset & page_mask) || offset > view->size || size > view->size - offset) return FALSE;
    for (SIZE_T p = 0; p < size; p += PAGE)
        if (get_page_vprot(addr + p) & VPROT_COMMITTED) return FALSE;
    if (!vm_prepare_image((uintptr_t)addr,size,raw)) return FALSE;
    set_view_page_vprot(view,addr,size,VPROT_COMMITTED | VPROT_READ | VPROT_WRITE);
    return TRUE;
}

static NTSTATUS map_file_into_view(struct file_view *view, const struct image_source *file, SIZE_T offset,
                                   SIZE_T length, SIZE_T file_start, BYTE prot, BOOL removable)
{
    SIZE_T file_length=file->length;
    if (file_start >= file_length || offset > view->size || length > view->size-offset)
        return STATUS_INVALID_IMAGE_FORMAT;
    uintptr_t va=(uintptr_t)view->base + offset;
    size_t bytes=min(length,file_length-file_start);
    if (file->pages) {
        /* Only defer complete groups in this contiguous section. Copy
         * both edges eagerly, including all PE alignment padding. */
        size_t prefix=(-va)&(VM_IMAGE_GROUP-1);
        if (prefix<bytes && bytes-prefix>=VM_IMAGE_GROUP) {
            size_t lazy=(bytes-prefix)&~(size_t)(VM_IMAGE_GROUP-1);
            if (prefix) copy_image(file,file_start,vm_host(va),prefix);
            vm_defer_image(file->pages,va+prefix,file_start+prefix,lazy);
            va+=prefix+lazy;
            file_start+=prefix+lazy;
            bytes-=prefix+lazy;
        }
    }
    if (bytes) copy_image(file,file_start,vm_host(va),bytes);
    return STATUS_SUCCESS;
}

static NTSTATUS map_sections(struct file_view *view, IMAGE_NT_HEADERS *nt, SIZE_T header_size, const struct image_source *fd)
{
    char *ptr = view->base;
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    const SIZE_T align_mask = page_mask, total_size = view->size;
    const struct { SIZE_T st_size; } st = { fd->length };
    unsigned i;
    BOOL removable = TRUE;
#define WARN_(ch) WARN
#define ERR_(ch) ERR
#define TRACE_(ch) TRACE
#include "wine-image.inc"
    return STATUS_SUCCESS;
done:
    return STATUS_INVALID_IMAGE_FORMAT;
}

static NTSTATUS populate_image(struct file_view *view, unsigned headers, const struct image_source *file)
{
    uintptr_t va=(uintptr_t)view->base;
    if (!prepare_section(view, 0, ROUND_SIZE(0, headers, page_mask), headers)) return STATUS_NO_MEMORY;
    IMAGE_DOS_HEADER *dos = vm_host(va);
    copy_image(file,0,dos,headers);
    if (headers < sizeof(*dos) || (unsigned)dos->e_lfanew > headers) goto invalid;
    unsigned offset = dos->e_lfanew;
    if (sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) > headers-offset) goto invalid;
    IMAGE_NT_HEADERS *nt = (void *)((BYTE *)dos + offset);
    SIZE_T table = offset + offsetof(IMAGE_NT_HEADERS, OptionalHeader) + nt->FileHeader.SizeOfOptionalHeader;
    if (table > headers || nt->FileHeader.NumberOfSections > (headers-table)/sizeof(IMAGE_SECTION_HEADER)) goto invalid;
    return map_sections(view, nt, headers, file);
invalid:
    return STATUS_INVALID_IMAGE_FORMAT;
}

static NTSTATUS attach_image_section(struct guest_section *section,uintptr_t *base,ULONG flags)
{
    struct guest_section_view *link=vm_frames(PAGE);
    if (!link) return STATUS_NO_MEMORY;
    struct file_view *view;
    unsigned prot=SEC_IMAGE|SEC_FILE|VPROT_READ|VPROT_WRITE;
    if (!section->no_execute) prot|=VPROT_EXEC;
    NTSTATUS status=map_view(&view,(void *)*base,section->image_size,flags,prot,0,0,granularity_mask);
    if (!status) {
        const struct image_source file={section->frames,section->file_length,section->no_execute,section->pages};
        status=populate_image(view,section->headers,&file);
        if (!status) {
            ++section->refs;
            *link=(struct guest_section_view){guest_section_views,section,view,FALSE,0};
            guest_section_views=link;
            *base=(uintptr_t)view->base;
            return STATUS_SUCCESS;
        }
        delete_view(view);
    }
    vm_release_frames(link,PAGE);
    return status;
}

static uintptr_t map_image(uintptr_t preferred, unsigned size, unsigned headers, unsigned file_length, unsigned handle)
{
    if (!headers || headers>size || headers>file_length) return 0;
    uintptr_t va=reserve_view(preferred,size,SEC_IMAGE|SEC_FILE);
    if (!va) return 0;
    struct file_view *view=find_view((void *)va,size);
    const struct image_source file={NULL,file_length,FALSE,vm_open_image(handle)};
    NTSTATUS status=populate_image(view,headers,&file);
    vm_close_image(file.pages);
    if (!status) return va;
    delete_view(view);
    return 0;
}

__attribute__((export_name("mapImage")))
uintptr_t map_image_exclusive(uintptr_t preferred, unsigned size, unsigned headers, unsigned file_length, unsigned handle)
{
    begin_mapping();
    uintptr_t va = map_image(preferred,size,headers,file_length,handle);
    end_mapping();
    return va;
}

__attribute__((import_module("browser"), import_name("forgetMappedImage")))
extern void forget_mapped_image(uintptr_t base);

__attribute__((export_name("release_mapped_image")))
void release_mapped_image(uintptr_t base)
{
    begin_mapping();
    struct file_view *view=find_view((void *)base,1);
    if (view && (uintptr_t)view->base==base && (view->protect&SEC_IMAGE)) {
        delete_view(view);
        forget_mapped_image(base);
    }
    end_mapping();
}
