/* Wine VM runs on the core side: addresses in a view are guest addresses,
 * while the view tree and NT syscall arguments are private Wasm objects. */
#include "ntstatus.h"
#include "ddk/wdm.h"
#include "wine/rbtree.h"
#include "../../process/memory.h"
#include "wine-virtual.inc"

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
static void set_page_vprot(void *addr, size_t size, BYTE prot)
{
    if (!size) return;
    if (!fits(addr,size) || ((uintptr_t)addr & page_mask)) __builtin_trap();
    size = ROUND_SIZE(0,size,page_mask);
    uintptr_t start=(uintptr_t)addr;
    if (!prot) vm_clear(start,size);
    else {
        unsigned rights=get_unix_prot(prot);
        for (uintptr_t va=start; va<start+size; va+=PAGE) vm_install(va,prot,rights);
    }
    invalidate_pages(start,start+size);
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

void map_page(uintptr_t va, unsigned rights)
{
    void *addr = (void *)va;
    struct file_view *view = find_view(addr,PAGE);
    if (!view || !(view->protect & SEC_FILE) || va%PAGE || rights>7) __builtin_trap();
    set_page_vprot(addr,PAGE,rights | VPROT_COMMITTED);
}

/* Windows and Wine expose this per-process page at a fixed guest address.
 * It is seeded from guest properties, never copied from the remote host. */
int map_shared_user_data(unsigned processors)
{
    struct file_view *view;
    uintptr_t address = EXECUTE_SHARED_USER_DATA;
    C_ASSERT(sizeof(KUSER_SHARED_DATA) <= PAGE);
    C_ASSERT(offsetof(KUSER_SHARED_DATA, UserModeGlobalLogger) == 0x380);
    if (map_view(&view, (void *)address, PAGE, 0, SEC_FILE | VPROT_READ, 0, 0, 0) ||
        !vm_prepare_contiguous(address, PAGE)) return FALSE;
    map_page(address, READ);
    /* The host-side mapping initializes the backing page; guest permissions
     * stay read-only, including through NtProtectVirtualMemory's section checks. */
    KUSER_SHARED_DATA *data = vm_host(address);
    static const WCHAR system_root[] = L"C:\\Windows";
    __builtin_memcpy(data->NtSystemRoot, system_root, sizeof(system_root));
    data->ImageNumberLow = IMAGE_FILE_MACHINE_I386;
    data->ImageNumberHigh = IMAGE_FILE_MACHINE_AMD64;
    data->NativeProcessorArchitecture = PROCESSOR_ARCHITECTURE_AMD64;
    data->ActiveProcessorCount = processors;
    data->ActiveGroupCount = 1;
    data->UnparkedProcessorCount = processors;
    data->NXSupportPolicy = NX_SUPPORT_POLICY_OPTIN;
    data->QpcFrequency = EXECUTE_QPC_FREQUENCY;
    /* The shared page advertises the guest's counter frequency, but leaves
     * the direct timer path and ETW logger disabled. */
    return TRUE;
}

/* Only the guest's own basic topology and address-space geometry.
 * Native DLLs must never forward this service to the real kernel. */
uint32_t query_guest_system_information(unsigned kind, uintptr_t buffer, unsigned size, uintptr_t length)
{
    if (kind != SystemBasicInformation) return STATUS_INVALID_INFO_CLASS;
    const ULONG needed = sizeof(SYSTEM_BASIC_INFORMATION);
    if (length && !guest_can_access(length, sizeof(needed), WRITE)) return STATUS_ACCESS_VIOLATION;
    if (size != needed)
    {
        if (length) guest_write(length, &needed, sizeof(needed));
        return STATUS_INFO_LENGTH_MISMATCH;
    }
    if (!guest_can_access(buffer, needed, WRITE)) return STATUS_ACCESS_VIOLATION;
    const KUSER_SHARED_DATA *shared = vm_host(EXECUTE_SHARED_USER_DATA);
    const unsigned processors = shared->ActiveProcessorCount;
    const ULONG pages = __builtin_wasm_memory_size(0) * (65536 / PAGE);
    SYSTEM_BASIC_INFORMATION basic = {0};
    C_ASSERT(sizeof(SYSTEM_BASIC_INFORMATION) == 64);
    basic.PageSize = PAGE;
    basic.MmLowestPhysicalPage = 1;
    basic.MmHighestPhysicalPage = pages;
    basic.MmNumberOfPhysicalPages = pages - 1;
    basic.AllocationGranularity = granularity_mask + 1;
    basic.LowestUserAddress = address_space_start;
    basic.HighestUserAddress = (char *)host_addr_space_limit - 1;
    basic.NumberOfProcessors = processors;
    basic.ActiveProcessorsAffinityMask = processors >= 64 ? ~(ULONG_PTR)0 : ((ULONG_PTR)1 << processors) - 1;
    guest_write(buffer, &basic, needed);
    if (length) guest_write(length, &needed, sizeof(needed));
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

void discard_guest_nls_view(uintptr_t address)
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

uint32_t wine_vm_call(unsigned op, uintptr_t process, uintptr_t *addr, size_t *size,
                      uintptr_t zero_bits, unsigned flags, unsigned prot, unsigned *old)
{
    if (op == VM_PROTECT && (*addr & ~(uintptr_t)(PAGE - 1)) == EXECUTE_SHARED_USER_DATA &&
        prot != PAGE_READONLY) return STATUS_INVALID_PAGE_PROTECTION;
    /* Features requiring additional page-fault or host facilities are unavailable here. */
    if ((op != VM_FREE && (prot & PAGE_GUARD)) ||
        (op == VM_ALLOC && (flags & (MEM_WRITE_WATCH | MEM_PHYSICAL)))) return STATUS_NOT_SUPPORTED;
    switch (op) {
    case VM_ALLOC: return NtAllocateVirtualMemory((HANDLE)process,(void **)addr,zero_bits,size,flags,prot);
    case VM_FREE: return NtFreeVirtualMemory((HANDLE)process,(void **)addr,size,flags);
    default: return NtProtectVirtualMemory((HANDLE)process,(void **)addr,size,prot,old);
    }
}

static void discard_contents(void *addr, size_t size)
{
    if (!fits(addr,size)) __builtin_trap();
    for (size_t off=0; off<size; off+=PAGE) {
        void *page = vm_host((uintptr_t)addr+off);
        if (page) __builtin_memset(page,0,PAGE);
    }
}

/* The browser supplies the file bytes. The PE headers have already been
 * bounded by the caller. Keep file offsets separate from guest addresses. */
__attribute__((import_module("browser"), import_name("readImage")))
extern void read_image(unsigned offset, void *dest, unsigned size);

static BOOL prepare_section(struct file_view *view, SIZE_T offset, SIZE_T size)
{
    char *addr = (char *)view->base + offset;
    if ((offset & page_mask) || offset > view->size || size > view->size - offset) return FALSE;
    for (SIZE_T p = 0; p < size; p += PAGE)
        if (get_page_vprot(addr + p) & VPROT_COMMITTED) return FALSE;
    if (!vm_prepare_contiguous((uintptr_t)addr,size)) return FALSE;
    set_page_vprot(addr, size, VPROT_COMMITTED | VPROT_READ | VPROT_WRITE);
    return TRUE;
}

static NTSTATUS map_file_into_view(struct file_view *view, SIZE_T file_length, SIZE_T offset,
                                   SIZE_T length, SIZE_T file_start, BYTE prot, BOOL removable)
{
    if (file_start >= file_length || offset > view->size || length > view->size-offset)
        return STATUS_INVALID_IMAGE_FORMAT;
    read_image(file_start, vm_host((uintptr_t)view->base + offset), min(length, file_length-file_start));
    return STATUS_SUCCESS;
}

static NTSTATUS map_sections(struct file_view *view, IMAGE_NT_HEADERS *nt, SIZE_T header_size, SIZE_T fd)
{
    char *ptr = view->base;
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    const SIZE_T align_mask = page_mask, total_size = view->size;
    const struct { SIZE_T st_size; } st = { fd };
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

static uintptr_t map_image(uintptr_t preferred, unsigned size, unsigned headers, unsigned file_length)
{
    if (!headers || headers > size || headers > file_length) return 0;
    uintptr_t va = reserve_view(preferred, size, SEC_IMAGE | SEC_FILE);
    if (!va) return 0;
    struct file_view *view = find_view((void *)va, size);
    if (!prepare_section(view, 0, ROUND_SIZE(0, headers, page_mask))) goto invalid;
    IMAGE_DOS_HEADER *dos = vm_host(va);
    read_image(0, dos, headers);
    if (headers < sizeof(*dos) || (unsigned)dos->e_lfanew > headers) goto invalid;
    unsigned offset = dos->e_lfanew;
    if (sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) > headers-offset) goto invalid;
    IMAGE_NT_HEADERS *nt = (void *)((BYTE *)dos + offset);
    SIZE_T table = offset + offsetof(IMAGE_NT_HEADERS, OptionalHeader) + nt->FileHeader.SizeOfOptionalHeader;
    if (table > headers || nt->FileHeader.NumberOfSections > (headers-table)/sizeof(IMAGE_SECTION_HEADER)) goto invalid;
    if (!map_sections(view, nt, headers, file_length)) return va;
invalid:
    delete_view(view);
    return 0;
}

__attribute__((export_name("mapImage")))
uintptr_t map_image_exclusive(uintptr_t preferred, unsigned size, unsigned headers, unsigned file_length)
{
    begin_mapping();
    uintptr_t va = map_image(preferred,size,headers,file_length);
    end_mapping();
    return va;
}
