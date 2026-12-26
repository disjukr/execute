/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "process-services.h"
#include "win32u-services.h"
#include <stdint.h>
#include <stddef.h>
#include "cpu.h"

#define EXPORT(n) __attribute__((export_name(n)))
#include "memory.h"
#include "bulk.h"
#include "raster-service.h"
#ifdef EXECUTE_TEST_RASTER
EXPORT("testRaster") int test_raster(unsigned kind,uintptr_t args) { return raster_request(kind,args); }
#endif
#include "wnf-query.h"
#include "wnf-subscription.h"
#include "static-unwind.h"
#include "software-terminal.h"
#include "cwd-layout.h"
#include "services.h"
#include "builtin-images.h"
static uint64_t software_raise_ntdll_base;
EXPORT("bindSoftwareRaiseBuiltinNtdll")
void bind_software_raise_builtin_ntdll(uint64_t image)
{
    /* Called only for the ordinary bundled, byte-pinned ntdll image in the
     * process loader. Keep the registered identity process owned. */
    if (!software_raise_ntdll_base && image && image<VA_LIMIT-EXECUTE_SOFTWARE_RAISE_RETURN_RVA)
        software_raise_ntdll_base=image;
}
EXPORT("builtinImage") const void *builtin_image(unsigned i) {
    return i < sizeof(builtin_images)/sizeof(*builtin_images) ? builtin_images[i].data : 0;
}
EXPORT("builtinSize") unsigned builtin_size(unsigned i) {
    return i < sizeof(builtin_images)/sizeof(*builtin_images) ? builtin_images[i].size : 0;
}

struct execution_cpu {
#ifndef EXECUTE_PULMU_CPU
    struct execution_cpu *next;
    uint64_t flush_start, flush_end;
    unsigned busy;
#endif
    unsigned section_count;
#ifndef EXECUTE_PULMU_CPU
    uint64_t section_pages[64];
#endif
    _Alignas(32) unsigned char storage[PROCESS_CPU_SIZE];
};
#ifndef EXECUTE_PULMU_CPU
#define CPU_BYTES ((sizeof(struct execution_cpu) + PAGE-1) & ~(size_t)(PAGE-1))
static struct execution_cpu first_cpu;
static struct execution_cpu *cpu_list;
#endif

struct guest_thread {
    process_regs context;
    uint64_t teb, stack_top;
    uintptr_t stack_bottom, stack_limit;
    uint64_t seh_root_entry;
    uint32_t pid, tid, return_value;
    uint32_t software_dispatching;
    unsigned impersonation_level;
    struct guest_token_state *thread_token;
    struct guest_thread *next;
    uint64_t affinity;
    unsigned ideal_processor;
    uint64_t software_entry_pc, software_map_version;
    uint64_t icount, tsc_offset;
    uint64_t builtin_leaf_calls;
    unsigned trace_pulmu, service_depth;
    double cpu_ms, pulmu_ms, service_ms;
    unsigned wine_polls;
    uint32_t wow_leaf_gate, wow_context;
#ifdef EXECUTE_PULMU_CPU
    /* One thread owns the register file and translation cache, even
     * after its browser worker is replaced. The mapping writer advances
     * mapping_version to revoke data and executable translations. */
    uint64_t page_tags[64], page_hosts[64], page_locks[64];
    uint64_t page_version;
    struct execution_cpu processor;
    process_cpu *executing;
    uint64_t builtin_leaf_returns;
#else
    uint64_t jit_versions[KW_SHARED_JIT_SLOTS];
    uint64_t jit_requested[KW_SHARED_JIT_SLOTS];
    struct pulmu_map *pulmu;
#endif
    unsigned unsupported_csr;
    uint16_t cwd_snapshot[GUEST_CWD_CAPACITY];
};
static struct guest_thread main_thread;
static uint64_t process_affinity;

/* C-created register files start zeroed.
 * The x87 two-bit tags are all empty (11), not all valid (00), at startup. */
static void init_fp_state(process_regs *context) {
    context->fpu_cw = 0x037f;
    context->fpu_tw = 0xffff;
    context->mxcsr = 0x1f80;
    /* Match the x86-64-v3 reset state. XGETBV(0) exposes x87, XMM
     * and YMM state to code checking OS support after CPUID.OSXSAVE. */
    context->xcr0 = 0x7;
}

struct worker_thread {
    struct guest_thread state;
    /* The main Wasm stack also reserves 1 MiB. A worker can traverse the
     * same nested loader and guest callback paths, including TLS attach. */
    _Alignas(16) unsigned char native_stack[1024*1024];
};
#define WORKER_BYTES ((sizeof(struct worker_thread) + PAGE-1) & ~(size_t)(PAGE-1))

__attribute__((import_module("thread"),import_name("current"))) struct guest_thread *current_thread(void);
__attribute__((import_module("thread"),import_name("setCurrent"))) void set_current_thread(struct guest_thread *);
#define active current_thread()
#define regs active->context

#ifdef EXECUTE_PULMU_CPU
__attribute__((import_module("browser"),import_name("pulmuClock")))
extern double pulmu_clock(void);
#else
__attribute__((import_module("thread"),import_name("callJit")))
extern uint64_t call_jit(unsigned,uint64_t,uint64_t,uint64_t,uint64_t);
__attribute__((import_module("browser"),import_name("requestSharedJit")))
extern void request_shared_jit(unsigned, uint64_t);
uint64_t shared_jit_enter(unsigned slot,uint64_t generation,uint64_t regs_ptr,
                          uint64_t cpu_ptr,uint64_t irq,uint64_t budget) {
    struct guest_thread *thread = active;
    if (thread->jit_versions[slot] != generation) {
        /* Keep executing decoded ops until the broker sends this worker
         * the matching compiled module. Never wait while holding a pin. */
        if (thread->jit_requested[slot] != generation) {
            thread->jit_requested[slot] = generation;
            request_shared_jit(slot, generation);
        }
        return UINT64_MAX;
    }
    return call_jit(slot,regs_ptr,cpu_ptr,irq,budget);
}
EXPORT("jitSlots") unsigned jit_slots(void) { return KW_SHARED_JIT_SLOTS; }
EXPORT("jitVersions") uint64_t *jit_versions(void) { return active->jit_versions; }
#include "pulmu.h"
#endif
EXPORT("tracePulmu") void trace_pulmu(void) { active->trace_pulmu = 1; }
EXPORT("cpuMs") double cpu_ms(void) { return active ? active->cpu_ms : 0; }
EXPORT("serviceMs") double service_ms(void) { return active ? active->service_ms : 0; }
static uint8_t *ram;
static uint64_t base, gates;
#include "builtin-leaf.h"
void builtin_leaf_hit(void) { ++active->builtin_leaf_calls; }
EXPORT("builtinLeafCalls") uint64_t builtin_leaf_calls(void) { return active ? active->builtin_leaf_calls : 0; }
EXPORT("threadInstructionCharge") uint64_t thread_instruction_charge(void) { return active ? active->icount : 0; }
static uint64_t stack_argument(unsigned offset);
enum { NATIVE_QUERY_PROCESS, NATIVE_INIT_NLS, NATIVE_NLS_SECTION, NATIVE_QUERY_TOKEN, NATIVE_QUERY_WNF, NATIVE_OPEN_PROCESS_TOKEN, NATIVE_OPEN_KEY, NATIVE_QUERY_VALUE_KEY, NATIVE_CLOSE, NATIVE_QUERY_PERF_COUNTER, NATIVE_VIRTUAL_PROTECT, NATIVE_QUERY_LICENSE, NATIVE_QUERY_VIRTUAL_MEMORY, NATIVE_SET_PROCESS, NATIVE_CREATE_EVENT, NATIVE_SET_EVENT, NATIVE_RESET_EVENT, NATIVE_CLEAR_EVENT, NATIVE_WAIT_SINGLE, NATIVE_CREATE_SECTION, NATIVE_MAP_SECTION, NATIVE_UNMAP_SECTION, NATIVE_DUP_OBJECT, NATIVE_QUERY_THREAD, NATIVE_QUERY_WNF_NAME, NATIVE_TRACE_EVENT, NATIVE_OPEN_KEY_EX, NATIVE_OPEN_DIRECTORY, NATIVE_CREATE_MUTANT, NATIVE_RELEASE_MUTANT, NATIVE_OPEN_SEMAPHORE, NATIVE_CREATE_SEMAPHORE, NATIVE_RELEASE_SEMAPHORE, NATIVE_UPDATE_WNF, NATIVE_QUERY_SYSTEM_EX, NATIVE_SET_VALUE_KEY, NATIVE_QUERY_OBJECT, NATIVE_ENUM_KEY, NATIVE_QUERY_SYSTEM, NATIVE_OPEN_SECTION, NATIVE_UNMAP_SECTION_EX, NATIVE_SYSCALL_COUNT };
static uint64_t native_syscall_pc[NATIVE_SYSCALL_COUNT];
static uint64_t native_dxgk_feature_pc;
static uint64_t native_dxgk_enum_adapters_pc;
enum { WINE_CALL_HWND, WINE_CALL_HWND_PARAM, WINE_SET_WINDOW_LONG, WINE_SET_WINDOW_LONG_PTR, WINE_REGISTER_WINDOW_MESSAGE, WINE_GET_CLIPBOARD_FORMAT_NAME, WINE_GET_PROCESS_DPI_CONTEXT, WINE_GET_CLASS_NAME, WINE_GET_FOREGROUND_WINDOW, WINE_GET_THREAD_STATE, WINE_GET_WINDOW_TEXT, WINE_MESSAGE_CALL, WINE_GET_WINDOW_ANCESTOR, WINE_GET_GUI_THREAD_INFO, WINE_CALL_NO_PARAM, WINE_GET_KEYBOARD_STATE, WINE_GET_KEY_STATE, WINE_SET_FOCUS, WINE_BUILD_HWND_LIST, WINE_QUERY_WINDOW, WINE_GET_ASYNC_KEY_STATE, WINE_GET_CURSOR_POS, WINE_GET_PROP, WINE_SET_PROP, WINE_REMOVE_PROP, WINE_CALL_TWO_PARAM, WINE_GDI_CREATE_COMPATIBLE_DC, WINE_GDI_DELETE_OBJECT_APP, WINE_GDI_CREATE_DIB_SECTION, WINE_GDI_SELECT_BITMAP, WINE_GDI_GET_DC_DWORD, WINE_GDI_GET_OBJECT, WINE_GDI_GET_DC_OBJECT, WINE_GDI_ADD_MEM_FONT, WINE_GDI_REMOVE_MEM_FONT, WINE_GDI_CREATE_FONT, WINE_GDI_SELECT_FONT, WINE_GDI_GET_TEXT_METRICS, WINE_GDI_GET_FONT_DATA, WINE_GDI_GET_GLYPH_INDICES, WINE_GDI_GET_GLYPH_OUTLINE, WINE_GDI_GET_TEXT_FACE, WINE_GDI_GET_TEXT_EXTENT, WINE_GDI_EXT_TEXT_OUT, WINE_GDI_GET_AND_SET_DC_DWORD, WINE_GDI_BITBLT, WINE_GDI_ALPHA_BLEND, WINE_WIN32U_COUNT };
static uint64_t wine_win32u_pc[WINE_WIN32U_COUNT];
static uintptr_t locale_view;
__attribute__((import_module("browser"),import_name("loadLocaleNls"))) extern uintptr_t load_locale_nls(void);
__attribute__((import_module("browser"),import_name("loadCodePageNls")))
extern uintptr_t load_codepage_nls(unsigned codepage,uint32_t *mapped_size);
static uint32_t process_cookie;

EXPORT("bindNativeSyscallPC") void bind_native_syscall_pc(unsigned kind, uint64_t pc) {
    if (kind < NATIVE_SYSCALL_COUNT && !native_syscall_pc[kind]) native_syscall_pc[kind] = pc;
}

EXPORT("bindNativeDxgkFeaturePC") void bind_native_dxgk_feature_pc(uint64_t pc)
{
    if (!native_dxgk_feature_pc) native_dxgk_feature_pc=pc;
}

__attribute__((import_module("browser"),import_name("wow64Module")))
extern unsigned wow64_module(unsigned op,unsigned handle,unsigned value,unsigned size);
__attribute__((import_module("browser"),import_name("processRequest")))
extern unsigned process_request(unsigned op, unsigned handle, unsigned timeout, const void *path,
                                const void *command, unsigned *values);
#include "warp-kmt.h"
#include "composition-input.h"
#include "child-memory.h"

EXPORT("bindNativeDxgkEnumAdaptersPC") void bind_native_dxgk_enum_adapters_pc(uint64_t pc)
{
    if (!native_dxgk_enum_adapters_pc) native_dxgk_enum_adapters_pc=pc;
}

static uint32_t enumerate_guest_dxgk_adapters(uint64_t address)
{
    struct { uint64_t filter; uint32_t count; uint32_t padding; uint64_t adapters; } request;
    enum { STATUS_INVALID_PARAMETER=0xc000000d, STATUS_BUFFER_TOO_SMALL=0xc0000023 };
    if (!address || !guest_can_access(address,sizeof(request),READ))
        return STATUS_INVALID_PARAMETER;
    guest_read(&request,address,sizeof(request));
    if (request.filter & ~UINT64_C(7)) return STATUS_INVALID_PARAMETER;
    if (warp_kmt_profile()) return dispatch_warp_kmt(WARP_ENUM2,address+8);
    if (request.adapters && !request.count) return STATUS_BUFFER_TOO_SMALL;
    /* The Windows sizing query returns the maximum, independent of the filter.
     * The guest has no WDDM adapter handles to return on the second call. */
    const uint32_t count=request.adapters ? 0 : 34;
    if (!guest_can_access(address+8,sizeof(count),WRITE)) return STATUS_INVALID_PARAMETER;
    guest_write(address+8,&count,sizeof(count));
    return 0;
}

static uint32_t query_guest_dxgk_feature(uint64_t address)
{
    struct { uint32_t adapter,feature; } query;
    enum { DXGK_FEATURE_GPUVAIOMMU=0x10000000, DXGK_FEATURE_KNOWN=2 };
    if (!guest_can_access(address,sizeof(query),READ)) return 0xc0000005;
    guest_read(&query,address,sizeof(query));
    /* The browser adapter does not expose a D3DKMT handle or WDDM IOMMU.
     * The global query can still identify this capability as unavailable. */
    if (query.adapter || query.feature<DXGK_FEATURE_GPUVAIOMMU) return 0xc000000d;
    if (query.feature!=DXGK_FEATURE_GPUVAIOMMU) return 0xc00000bb;
    const uint16_t result[]={0,DXGK_FEATURE_KNOWN};
    if (!guest_can_access(address+sizeof(query),sizeof(result),WRITE)) return 0xc0000005;
    guest_write(address+sizeof(query),result,sizeof(result));
    return 0;
}

EXPORT("bindWineWin32uPC") void bind_wine_win32u_pc(unsigned kind, uint64_t pc) {
    if (kind < WINE_WIN32U_COUNT && !wine_win32u_pc[kind]) wine_win32u_pc[kind] = pc;
}

static void init_nls_files(void) {
    uint64_t address = regs.gpr[10], locale = regs.gpr[2];
    uint32_t lcid;
    guest_read(&lcid, EXECUTE_SHARED_USER_DATA + EXECUTE_LOCALE_OFFSET, sizeof(lcid));
    if (!guest_can_access(address,sizeof(locale_view),WRITE) || !guest_can_access(locale,sizeof(lcid),WRITE)) {
        regs.gpr[0] = 0xc0000005; /* STATUS_ACCESS_VIOLATION */
        return;
    }
    uintptr_t view = __atomic_load_n(&locale_view,__ATOMIC_ACQUIRE);
    if (!view) {
        uintptr_t candidate = load_locale_nls();
        if (candidate) {
            if (__atomic_compare_exchange_n(&locale_view,&view,candidate,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
                view = candidate;
            else discard_guest_data_view(candidate);
        } else view = __atomic_load_n(&locale_view,__ATOMIC_ACQUIRE);
    }
    if (!view) {
        regs.gpr[0] = 0xc0000034; /* STATUS_OBJECT_NAME_NOT_FOUND */
        return;
    }
    guest_write(address,&view,sizeof(view));
    guest_write(locale,&lcid,sizeof(lcid));
    regs.gpr[0] = 0;
}

static void get_nls_section(void) {
    const unsigned type=regs.gpr[10], codepage=regs.gpr[2];
    uintptr_t address=regs.gpr[9], size=stack_argument(40);
    if (type!=11) { regs.gpr[0]=0xc00000ef; return; } /* STATUS_INVALID_PARAMETER_1 */
    if (!guest_can_access(address,sizeof(uintptr_t),WRITE) || !guest_can_access(size,sizeof(size),WRITE)) {
        regs.gpr[0]=0xc0000005;
        return;
    }
    uint32_t mapped_size=0;
    const uintptr_t view = codepage ? load_codepage_nls(codepage,&mapped_size) : 0;
    if (!view) { regs.gpr[0]=0xc0000034; return; }
    uintptr_t length = (uintptr_t)mapped_size;
    guest_write(address,&view,sizeof(view));
    guest_write(size,&length,sizeof(length));
    regs.gpr[0]=0;
}

#include "registry-handle.h"
static int is_registry_handle(uint64_t handle) {
    return (handle & ~GUEST_REGISTRY_ID_MASK) == GUEST_REGISTRY_HANDLE &&
        (handle & GUEST_REGISTRY_ID_MASK) != 0;
}
struct native_unicode_arg { uint16_t length, capacity; uint32_t padding; uint64_t address; };
static int read_native_unicode(uint64_t address, struct native_unicode_arg *out) {
    if (!guest_can_access(address,sizeof(*out),READ)) return 0;
    guest_read(out,address,sizeof(*out));
    if ((out->length & 1) || out->length > out->capacity) return 0;
    return !out->length || guest_can_access(out->address,out->length,READ);
}
__attribute__((import_module("browser"),import_name("openNativeRegistryKey")))
extern unsigned open_native_registry_key(unsigned root,uint64_t path,unsigned chars,unsigned access,unsigned *result,int create);
__attribute__((import_module("browser"),import_name("readNativeRegistryValue")))
extern unsigned read_native_registry_value(unsigned handle,uint64_t name,unsigned chars,
        unsigned info_class,uint64_t buffer,unsigned capacity,unsigned *required);
__attribute__((import_module("browser"),import_name("closeNativeRegistryKey")))
extern unsigned close_native_registry_key(unsigned handle);
__attribute__((import_module("browser"),import_name("writeNativeRegistryValue")))
extern unsigned write_native_registry_value(unsigned handle,uint64_t name,unsigned chars,
        unsigned type,uint64_t buffer,unsigned size);

static uint32_t open_registry_key(uint64_t output, unsigned access, uint64_t attributes,
                                  int create, uint64_t disposition) {
    struct { uint32_t length, pad; uint64_t root, object; uint32_t attributes, pad2; uint64_t security, quality; } attr;
    struct native_unicode_arg key;
    if (!guest_can_access(output,8,WRITE) || !guest_can_access(attributes,sizeof(attr),READ) ||
        (disposition && !guest_can_access(disposition,4,WRITE))) {
        return 0xc0000005;
    }
    guest_read(&attr,attributes,sizeof(attr));
    if (attr.length!=sizeof(attr) || (attr.attributes & ~0x40u) || attr.security || attr.quality) {
        return 0xc000000d;
    }
    if (attr.root && !is_registry_handle(attr.root)) { return 0xc0000008; }
    if (!read_native_unicode(attr.object,&key)) { return 0xc0000005; }
    unsigned result[2]={0};
    uint32_t status=open_native_registry_key(attr.root & GUEST_REGISTRY_ID_MASK,
        key.address,key.length/2,access,result,create);
    if (!status) {
        unsigned handle=result[0];
        if (!handle || handle>GUEST_REGISTRY_ID_MASK) status=0xc0000008;
        else {
            uint64_t tagged = GUEST_REGISTRY_HANDLE | handle;
            guest_write(output,&tagged,sizeof(tagged));
            if (disposition) guest_write(disposition,&result[1],sizeof(result[1]));
        }
    }
    return status;
}

static uint32_t query_registry_value(uint64_t handle, uint64_t name, unsigned kind,
                                     uint64_t buffer, unsigned size, uint64_t length) {
    if (!is_registry_handle(handle)) { return 0xc0000008; }
    struct native_unicode_arg key;
    unsigned required=0;
    if (kind!=0 && kind!=1 && kind!=2 && kind!=4) return 0xc000000d;
    if (!guest_can_access(length,4,WRITE) || (size && !guest_can_access(buffer,size,WRITE)) ||
        !read_native_unicode(name,&key)) { return 0xc0000005; }
    unsigned status=read_native_registry_value(handle & GUEST_REGISTRY_ID_MASK,key.address,key.length/2,
        kind,buffer,size,&required);
    if (!status || status==0xc0000023 || status==0x80000005) guest_write(length,&required,sizeof(required));
    return status;
}

static void set_registry_value(uint64_t handle) {
    uint64_t buffer=stack_argument(40);
    unsigned size=stack_argument(48);
    struct native_unicode_arg name;
    if (!is_registry_handle(handle)) { regs.gpr[0]=0xc0000008; return; }
    if (regs.gpr[8]) { regs.gpr[0]=0xc000000d; return; }
    if (size>65536) { regs.gpr[0]=0xc0000904; return; }
    if ((size && !guest_can_access(buffer,size,READ)) ||
        !read_native_unicode(regs.gpr[2],&name)) { regs.gpr[0]=0xc0000005; return; }
    regs.gpr[0]=write_native_registry_value(handle & GUEST_REGISTRY_ID_MASK,name.address,
        name.length/2,regs.gpr[9],buffer,size);
}

__attribute__((import_module("browser"),import_name("performanceCounter"))) extern uint64_t performance_counter(void);
extern uint32_t query_guest_utc_time(uintptr_t);

static uint32_t query_performance_counter(uintptr_t counter, uintptr_t frequency) {
    if ((counter && !guest_can_access(counter,8,WRITE)) ||
        (frequency && !guest_can_access(frequency,8,WRITE))) return 0xc0000005;
    uint64_t hz=EXECUTE_QPC_FREQUENCY;
    if (counter) {
        uint64_t value=performance_counter();
        guest_write(counter,&value,sizeof(value));
    }
    if (frequency) guest_write(frequency,&hz,sizeof(hz));
    return 0;
}

#include "composition.h"

static void query_process_information(void) {
    uint32_t status = 0xc0000003; /* STATUS_INVALID_INFO_CLASS */
    if (regs.gpr[10] != UINT64_MAX) status = 0xc0000008; /* STATUS_INVALID_HANDLE */
    else if ((uint32_t)regs.gpr[2] == 36) { /* ProcessCookie */
        uint64_t buffer = regs.gpr[8], length = stack_argument(40);
        uint32_t size = sizeof(process_cookie);
        if (length && !guest_can_access(length,sizeof(size),WRITE)) status = 0xc0000005;
        else if ((uint32_t)regs.gpr[9] != size) {
            if (length) guest_write(length,&size,sizeof(size));
            status = 0xc0000004; /* STATUS_INFO_LENGTH_MISMATCH */
        } else if (!guest_can_access(buffer,size,WRITE)) status = 0xc0000005;
        else {
            guest_write(buffer,&process_cookie,size);
            if (length) guest_write(length,&size,sizeof(size));
            status = 0;
        }
    }
    regs.gpr[0] = status;
}
EXPORT("system_information_gate") uintptr_t system_information_gate(void) {
    return gates + 2 + 2 * NT_QUERY_SYSTEM;
}
EXPORT("csr_connect_gate") uintptr_t csr_connect_gate(void) {
    return gates + 2 + 2 * CSR_CONNECT_BASE;
}
EXPORT("dll_handle_gate") uintptr_t dll_handle_gate(void) {
    return gates + 2 + 2 * GET_DLL_HANDLE;
}
EXPORT("fls_service_gate") uintptr_t fls_service_gate(unsigned op) {
    static const unsigned gate[] = { FLS_ALLOC, FLS_FREE, FLS_GET, FLS_SET };
    return op < sizeof(gate)/sizeof(gate[0]) ? gates + 2 + 2 * gate[op] : 0;
}
EXPORT("ldr_load_gate") uintptr_t ldr_load_gate(void) {
    return gates + 2 + 2 * LDR_LOAD_DLL;
}
EXPORT("ldr_proc_gate") uintptr_t ldr_proc_gate(unsigned extended) {
    return gates + 2 + 2 * (extended ? LDR_PROC_EX : LDR_PROC);
}
EXPORT("dynamic_tls_gate") uintptr_t dynamic_tls_gate(unsigned kind)
{
    static const unsigned svc[]={TLS_ALLOC,TLS_FREE,TLS_GET,TLS_SET,NT_TLS_ALLOC,NT_TLS_FREE,NT_TLS_SET};
    return kind<sizeof(svc)/sizeof(svc[0]) ? gates+2+svc[kind]*2 : 0;
}
EXPORT("module_query_gate") uintptr_t module_query_gate(unsigned kind)
{
    static const unsigned gates_for_query[]={MODULE_FILENAME_W,MODULE_HANDLE_A,MODULE_HANDLE_W,GET_PROC_ADDRESS,RESOLVE_DELAY};
    return kind<sizeof(gates_for_query)/sizeof(gates_for_query[0])
        ? gates + 2 + gates_for_query[kind] * 2 : 0;
}
EXPORT("heap_service_gate") uintptr_t heap_service_gate(unsigned op) {
    static const unsigned gate[] = { HEAP_ALLOC, HEAP_FREE, HEAP_SIZE, HEAP_REALLOC };
    return op < sizeof(gate)/sizeof(gate[0]) ? gates + 2 + 2 * gate[op] : 0;
}

__attribute__((import_module("browser"), import_name("consoleWrite")))
void console_write(const uint8_t *bytes, uint32_t length);


/* Use the executable's PE32+ stack defaults for the main thread and any
 * new thread without an explicit reservation. As for other guest mappings,
 * materialize the stack at allocation time, leaving its guard inaccessible. */
static size_t image_stack_reserve, image_stack_commit;
static size_t stack_reservation(size_t reserve, size_t commit) {
    if (reserve>VA_LIMIT || commit>VA_LIMIT) return 0;
    if (!reserve) reserve=EXECUTE_DEFAULT_STACK_RESERVE;
    commit=(commit+PAGE-1)&~(size_t)(PAGE-1);
    if (commit>=reserve) return (commit+0xfffff)&~(size_t)0xfffff;
    return (reserve+0xffff)&~(size_t)0xffff;
}

EXPORT("init") unsigned init(uint64_t image_base, uint64_t entry_pc, uint32_t pid, uint32_t tid,
                             size_t reserve, size_t commit) {
#ifdef EXECUTE_PULMU_CPU
    process_cpu *cpu = (process_cpu *)main_thread.processor.storage;
#else
    cpu_list = &first_cpu;
    process_cpu *cpu = (process_cpu *)first_cpu.storage;
#endif
    set_current_thread(&main_thread);
    active->pid = pid;
    active->tid = tid;
    image_stack_reserve = stack_reservation(reserve,commit);
    image_stack_commit = commit;
    if (!image_stack_reserve) return 0xc0000017;
    // The first Worker initializes this process and its zero-filled RAM.
    if (image_base < 65536 || image_base % 65536 || image_base >= (1ull << 47) || entry_pc < image_base || entry_pc >= VA_LIMIT)
        __builtin_trap();
    base = image_base;
    gates = EXECUTE_STARTUP_BASE + EXECUTE_GATE_OFFSET;
    cpu_init(cpu);
    wine_vm_init(65536);
    if (!reserve_startup(EXECUTE_STARTUP_BASE, EXECUTE_GUEST_STACK_OFFSET) ||
        !vm_prepare_contiguous(EXECUTE_STARTUP_BASE, EXECUTE_GUEST_STACK_OFFSET)) return 0xc0000017;
    active->stack_bottom=0;
    if (allocate_guest_stack(&active->stack_bottom,image_stack_reserve,image_stack_commit,&active->stack_limit))
        return 0xc0000017;
    active->stack_top=active->stack_bottom+image_stack_reserve;
    ram = vm_host(EXECUTE_STARTUP_BASE);
    cpu_set_root(cpu, vm_root());
    cpu_load_segment(&regs, 1, 0x33);
    cpu_load_segment(&regs, 2, 0x2b);
    cpu_load_segment(&regs, 0, 0x2b);
    cpu_load_segment(&regs, 3, 0x2b);
    process_write_flags(&regs,0x202);
    init_fp_state(&regs);
    regs.rip = entry_pc;
    regs.gpr[4] = active->stack_top - 40; // Win64 return PC and shadow space
    return 0;
}
/* Page table changes hold the mapping writer lease. Pulmu checks the
 * generation at the next entry on each thread. kwemu needs the affected
 * half-open span queued on every pooled CPU, including idle ones. */
static uint64_t mapping_version;
void invalidate_pages(uint64_t start, uint64_t end) {
    ++mapping_version;  /* Also invalidates outstanding software-entry proofs. */
#ifndef EXECUTE_PULMU_CPU
    for (struct execution_cpu *entry=cpu_list; entry; entry=entry->next) {
        if (!entry->flush_end || start<entry->flush_start) entry->flush_start=start;
        if (end>entry->flush_end) entry->flush_end=end;
    }
#endif
}
static uint64_t stack_argument(unsigned offset) {
    uint64_t value=0;
    for (unsigned i=0;i<8;++i)
        value |= (uint64_t)*translate(regs.gpr[4]+offset+i,READ) << (8*i);
    return value;
}
WINE_IMPORT("_cputs") int wine_cputs(const char *);
WINE_IMPORT("strchr") char *wine_strchr(const char *, int);
WINE_IMPORT("RtlNtStatusToDosErrorNoTeb") uint32_t wine_error(uint32_t);
WINE_IMPORT("RtlNtStatusToDosError") uint32_t wine_error_teb(uint32_t);
WINE_IMPORT("RtlGetLastNtStatus") uint32_t wine_last_status(void);
WINE_IMPORT("RtlSetLastWin32ErrorAndNtStatusFromNtStatus") void wine_set_error_status(uint32_t);
EXPORT("guest_console_write") int guest_console_write(uintptr_t va, unsigned length) {
    unsigned done=0;
    while (done<length) {
        unsigned n=PAGE-(va+done)%PAGE;
        if (n>length-done) n=length-done;
        console_write(translate(va+done,READ),n);
        done+=n;
    }
    return 1;
}

WINE_IMPORT("start_process") int start_process(uintptr_t image, uintptr_t stack, uintptr_t bottom, uintptr_t limit,
                                              uintptr_t path, uintptr_t command, uintptr_t cwd, unsigned pid, unsigned tid, unsigned processors,
                                              uintptr_t api_set_schema,uintptr_t startup);
WINE_IMPORT("RtlGetCurrentPeb") uintptr_t current_peb(void);
WINE_IMPORT("RtlSetLastWin32Error") extern void set_last_error(unsigned);
#include "wine-gdi-memory.h"
#include "font.h"
#include "wine-gdi-bitblt.h"
#include "wine-gdi-alpha.h"
WINE_IMPORT("GetCommandLineW") uintptr_t command_line(void);
WINE_IMPORT("process_heap_handle") uintptr_t process_heap_handle(void);
#define PATH_OFFSET (48*1024)
#define CMD_OFFSET (PATH_OFFSET + PAGE)
#define CWD_OFFSET (CMD_OFFSET + PAGE)
/* UNICODE_STRING stores its capacity in bytes in a USHORT, including the
 * terminator. Keep short strings inline and grow staging space only for a
 * process that needs it. Wine copies the strings into process parameters. */
#define STARTUP_TEXT_UNITS (UINT16_MAX/sizeof(uint16_t))
static uintptr_t extended_path,extended_command;
uintptr_t map_startup_block(unsigned bytes);
static void *startup_text(unsigned units,uintptr_t *extended,unsigned offset)
{
    if (units>STARTUP_TEXT_UNITS) return NULL;
    if (!*extended && units<=PAGE/sizeof(uint16_t)) return ram+offset;
    if (!*extended) *extended=map_startup_block(STARTUP_TEXT_UNITS*sizeof(uint16_t));
    return *extended ? vm_host(*extended) : NULL;
}
unsigned worker_tid(void) { return active->tid; }
struct guest_token_state **thread_token_address(void) { return &active->thread_token; }
unsigned guest_impersonation_level(void) { return active->impersonation_level; }
EXPORT("initialThreadToken") uintptr_t initial_thread_token(unsigned level)
{
    return allocate_thread_token(level,&active->impersonation_level);
}
EXPORT("NtCurrentTeb") uintptr_t guest_teb(void) { return active->teb; }
EXPORT("imageNameVA") uintptr_t image_name_va(void) { return extended_path ? extended_path : EXECUTE_STARTUP_BASE+PATH_OFFSET; }
EXPORT("imageName") void *image_name(unsigned units) { return startup_text(units,&extended_path,PATH_OFFSET); }
EXPORT("cwdBuffer") void *cwd_buffer(void) { return ram+CWD_OFFSET; }
EXPORT("commandBuffer") void *command_buffer(unsigned units) {

    // Keep the Wine shadow stack, executable gates, and x64 stack separate.
    for (unsigned p=0; p<EXECUTE_GATE_OFFSET; p+=PAGE)
        if (p != EXECUTE_WINE_DATA_GUARD) map_page(EXECUTE_STARTUP_BASE + p, READ|WRITE);
    map_page(EXECUTE_STARTUP_BASE + EXECUTE_GATE_OFFSET,READ|EXEC);
    *(uint64_t *)vm_host(active->stack_top-40) = gates;
    ram[EXECUTE_GATE_OFFSET] = 0xcc;
    for (unsigned i = 0; i < IMPORT_COUNT; ++i) {
        unsigned slot = EXECUTE_GATE_OFFSET + 2 + 2*i;
        ram[slot] = 0xcc;
        ram[slot+1] = 0xc3;
    }
    return startup_text(units,&extended_command,CMD_OFFSET);
}
EXPORT("mapStartupBlock") uintptr_t map_startup_block(unsigned bytes) {
    if (bytes < 28) return 0;
    size_t size = ((size_t)bytes + PAGE - 1) & ~(size_t)(PAGE - 1);
    uintptr_t va = reserve_startup(0, size);
    if (!va || !vm_prepare_contiguous(va, size)) return 0;
    // Only the host startup code copies the snapshot through the Wasm view;
    // the guest receives a non-executable, read-only mapping.
    for (size_t offset = 0; offset < size; offset += PAGE) map_page(va+offset, READ);
    return va;
}
EXPORT("mapApiSetSchema") uintptr_t map_api_set_schema(unsigned bytes) { return map_startup_block(bytes); }
EXPORT("begin") int begin(unsigned processors, uintptr_t api_set_schema, uint32_t cookie, uintptr_t startup,
                          unsigned physical_pages, unsigned user_lcid, unsigned system_lcid, unsigned ui_langid) {
    unsigned locales[] = { user_lcid, system_lcid, ui_langid };
    for (unsigned i = 0; i < 3; ++i)
        if (locales[i] < 0x400 || locales[i] > 0xffff || !(locales[i] & 0x3ff))
            locales[i] = EXECUTE_DEFAULT_LCID;
    process_cookie = cookie;
    if (!map_shared_user_data(processors,physical_pages,locales)) return 0;
    active->affinity=process_affinity=processors>=64 ? UINT64_MAX : (UINT64_C(1)<<processors)-1;
    active->ideal_processor=64;
    active->teb = EXECUTE_STARTUP_BASE;
    prepare_wine(EXECUTE_STARTUP_BASE+EXECUTE_WINE_DATA_OFFSET, gates);
    regs.gs_base = guest_teb();
    return start_process(base,active->stack_top,active->stack_bottom,active->stack_limit,
                         image_name_va(),extended_command ? extended_command : EXECUTE_STARTUP_BASE+CMD_OFFSET,
                         EXECUTE_STARTUP_BASE+CWD_OFFSET,active->pid,active->tid,processors,api_set_schema,startup);
}
EXPORT("enter") void enter(uint64_t pc, uint64_t instance, unsigned dll) {
    active->seh_root_entry = !dll && active==&main_thread ? pc : 0;
    regs.rip = pc;
    regs.gpr[4] = active->stack_top - 40;
    *(uint64_t *)vm_host(active->stack_top-40) = gates;
    regs.gpr[1] = dll ? instance : current_peb();
    regs.gpr[2] = dll;
    regs.gpr[8] = dll ? current_peb() : 0;
}
WINE_IMPORT("RtlExitUserProcess") __attribute__((noreturn)) void exit_process(uint32_t status);
WINE_IMPORT("TerminateProcess") unsigned terminate_guest_process(uint64_t handle,unsigned status);

WINE_IMPORT("CreateProcessW") int create_process(uint64_t,uint64_t,uint64_t,uint64_t,int,unsigned,uint64_t,uint64_t,uint64_t,uint64_t);
WINE_IMPORT("CreateProcessAsUserW") int create_process_as_user(uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,int,unsigned,uint64_t,uint64_t,uint64_t,uint64_t);
WINE_IMPORT("kernelbase_GetCurrentProcessId") unsigned current_pid(void);
WINE_IMPORT("kernelbase_GetCurrentThreadId") unsigned current_tid(void);
WINE_IMPORT("ResumeThread") unsigned resume_thread(uint64_t);
WINE_IMPORT("SuspendThread") unsigned suspend_thread(uint64_t);
WINE_IMPORT("WaitForSingleObject") unsigned wait_single(uint64_t,unsigned);
WINE_IMPORT("WaitForSingleObjectEx") unsigned wait_single_ex(uint64_t,unsigned,unsigned);
WINE_IMPORT("GetExitCodeProcess") int get_process_code(uint64_t,uint64_t);
WINE_IMPORT("CloseHandle") int close_handle(uint64_t);
WINE_IMPORT("RtlGetLastWin32Error") unsigned last_error(void);
EXPORT("process_call") unsigned process_call(unsigned op, unsigned handle, unsigned timeout,
                                             uintptr_t path, uintptr_t command, uintptr_t result) {
    unsigned values[4] = {0};
    unsigned bytes = op == RPC_PROCESS_CREATE ? 16 : 4;
    unsigned status = process_request(op,handle,timeout,(void *)path,(void *)command,values);
    /* A texture can outlive its final allocation through a shared NT handle.
     * Reclaim the view on the last close even if the guest never draws again. */
    if (!status && (op==RPC_OBJECT_CLOSE || op==RPC_NATIVE_OBJECT_CLOSE) &&
        __atomic_load_n(&warp_waiting_for_close,__ATOMIC_ACQUIRE)) {
        begin_mapping();
        collect_warp_backings();
        end_mapping();
    }
    if (!status && result) guest_write(result,values,bytes);
    return status;
}


__attribute__((import_module("browser"),import_name("fileInformation")))
unsigned browser_file_information(unsigned handle, unsigned operation, uint64_t *value);

#define PIPE_HANDLE(h) (((uint64_t)(h)&~UINT64_C(0x0ffffffc))==0x50000003u)
#define DISK_HANDLE(h) (((uint64_t)(h)&~UINT64_C(0x0ffffffc))==0x40000001u)

/* FileNameInformation and FileAllInformation have the same counted name
 * tail. Return the fixed fields and full name length even for a caller that
 * supplied only the minimum struct (as libuv does for stat). */
static unsigned query_file_name(unsigned handle,uintptr_t iosb,uintptr_t buffer,unsigned size,int all)
{
    enum { prefix=96 }; /* FIELD_OFFSET(FILE_ALL_INFORMATION, NameInformation) */
    uint64_t scratch[prefix/8+8193];
    unsigned offset=all ? prefix : 0;
    if (size<offset+8) return 0xc0000004;
    if (!guest_can_access(iosb,16,WRITE)) return 0xc0000005;
    unsigned status=all ? browser_file_information(handle,10,scratch) : 0;
    if (!status) status=browser_file_information(handle,7,scratch+offset/8);
    uint64_t result[2]={status,0};
    if (!status) {
        unsigned length=(unsigned)scratch[offset/8];
        if (length>sizeof(scratch)-offset-4) return 0xc000000d;
        unsigned bytes=offset+4+length;
        if (bytes>size) {
            bytes=size&~1u;
            result[0]=status=0x80000005; /* STATUS_BUFFER_OVERFLOW */
        }
        if (!guest_can_access(buffer,bytes,WRITE)) return 0xc0000005;
        guest_write(buffer,scratch,bytes);
        result[1]=bytes;
    }
    guest_write(iosb,result,sizeof(result));
    return status;
}

static unsigned file_information(int setting, uint64_t handle, uintptr_t iosb,
                                 uintptr_t buffer, unsigned size, unsigned info_class)
{
    unsigned operation;
    if (!setting && (info_class==9 || info_class==18))
        return handle>UINT32_MAX ? 0xc0000008 : query_file_name(handle,iosb,buffer,size,info_class==18);
    /* FileAccessInformation is per handle. FileModeInformation belongs to
     * the open file object, including the particular end of a pipe. */
    if (!setting && (info_class==8 || info_class==16)) {
        unsigned values[4]={0};
        if (size<4) return 0xc0000004;
        if (!guest_can_access(iosb,16,WRITE) || !guest_can_access(buffer,4,WRITE))
            return 0xc0000005;
        if (!PIPE_HANDLE(handle) && !DISK_HANDLE(handle)) return 0xc0000008;
        unsigned status=process_request(RPC_FILE_OBJECT,handle,info_class,NULL,NULL,values);
        if (status) return status;
        uint64_t bytes=4;
        guest_write(buffer,values,4);
        guest_write(iosb,&status,4);
        guest_write(iosb+8,&bytes,8);
        return 0;
    }
    if (info_class == 14) operation = setting ? 2 : 0; /* FilePositionInformation */
    else if (setting && info_class == 20) operation = 1; /* FileEndOfFileInformation */
    else if (!setting && info_class == 4) operation = 6; /* FileBasicInformation */
    else if (!setting && info_class == 5) operation = 4; /* FileStandardInformation */
    else if (!setting && info_class == 24) operation = 9; /* FilePipeLocalInformation */
    else return 0xc0000003;
    unsigned bytes = operation == 6 || operation == 9 ? 40 : operation == 4 ? 24 : 8;
    if (handle > UINT32_MAX) return 0xc0000008;
    if (size < bytes) return 0xc0000004;
    if (!guest_can_access(iosb,16,WRITE) || !guest_can_access(buffer,bytes,setting ? READ : WRITE))
        return 0xc0000005;
    uint64_t value[5]={0};
    if (setting) guest_read(value,buffer,8);
    if ((int64_t)value[0] < 0) return 0xc000000d;
    unsigned status=browser_file_information((unsigned)handle,operation,value);
    uint64_t result[2]={status,0};
    if (!status && !setting) {
        /* Guest files have exact byte allocation. */
        if (operation==4) {
            value[2]=value[1];
            value[1]=value[0];
        }
        guest_write(buffer,value,bytes);
        result[1]=bytes;
    }
    guest_write(iosb,result,sizeof(result));
    return status;
}

__attribute__((import_module("browser"),import_name("nativeSyncObject")))
extern unsigned request_native_sync(unsigned kind,unsigned root,unsigned access,unsigned flags,unsigned initial,unsigned max,
                                      uintptr_t name,unsigned chars,unsigned *values);
__attribute__((import_module("browser"),import_name("nativeJob")))
extern unsigned request_job(unsigned op,unsigned handle,unsigned argument,uintptr_t data,unsigned bytes,uintptr_t used);

/* Wine ntdll/unix/file.c ObjectNameInformation, with the guest's single
 * BaseNamedObjects directory and a 64-bit UNICODE_STRING in guest memory. */
static unsigned query_object_name(unsigned handle,uintptr_t out,unsigned length,uintptr_t used)
{
    static const uint16_t prefix[]=u"\\BaseNamedObjects\\";
    struct { unsigned bytes; uint16_t name[32768]; } __attribute__((aligned(8))) path;
    unsigned chars,start=0;
    if (DISK_HANDLE(handle) || PIPE_HANDLE(handle)) {
        unsigned status=browser_file_information(handle,8,(uint64_t *)&path);
        if (status) return status;
        chars=path.bytes/2;
    } else if ((handle&~GUEST_SECTION_MASK)==GUEST_SECTION_TAG) {
        unsigned status=guest_section_name(handle,path.name,&chars);
        if (status) return status;
        start=sizeof(prefix)/2-1;
    } else {
        unsigned values[4]={0};
        unsigned status=request_native_sync(6,handle,0,0,0,0,(uintptr_t)path.name,0,values);
        if (status) return status;
        chars=values[0];
        start=sizeof(prefix)/2-1;
    }
    if (chars>32766-start) return 0xc0000106;
    struct native_unicode_arg info={0};
    if (chars) {
        info.length=2*(start+chars);
        info.capacity=info.length+2;
        info.address=out+sizeof(info);
    }
    unsigned required=sizeof(info)+info.capacity;
    if (used && !guest_can_access(used,sizeof(required),WRITE)) return 0xc0000005;
    if (used) guest_write(used,&required,sizeof(required));
    if (length<required) return 0xc0000004;
    if (!guest_can_access(out,required,WRITE)) return 0xc0000005;
    if (chars) {
        if (start) guest_write(info.address,prefix,2*start);
        path.name[chars]=0;
        guest_write(info.address+2*start,path.name,2*(chars+1));
    }
    guest_write(out,&info,sizeof(info));
    return 0;
}

static unsigned query_guest_object(uint64_t handle,unsigned cls,uintptr_t out,unsigned length,uintptr_t used)
{
    if (handle>=UINT64_MAX-1) handle=(unsigned)handle;
    if (handle>UINT32_MAX) return 0xc0000008;
    if (cls==1) return query_object_name(handle,out,length,used);
    if (cls!=0 && cls!=2) return 0xc0000003;
    unsigned values[4]={0};
    int section=(handle&~GUEST_SECTION_MASK)==GUEST_SECTION_TAG;
    int file=PIPE_HANDLE(handle) || DISK_HANDLE(handle);
    struct guest_object_type type={0};
    _Static_assert(sizeof(type)==120,"broker object type layout");
    unsigned status=section ? guest_section_object(handle,cls,values) :
                    file ? process_request(RPC_FILE_OBJECT,handle,cls,NULL,NULL,values) :
                           process_request(RPC_OBJECT_INFO,handle,cls,&type,NULL,values);
    if (status) return status;

    struct basic_information { unsigned attributes,access,handles,pointers,reserved[10]; };
    struct type_information {
        uint16_t length,max_length;
        _Alignas(8) uint64_t buffer;
        unsigned objects,handles,usage[4],max_objects,max_handles,max_usage[4],invalid_attributes;
        unsigned read_access,write_access,execute_access,all_access,valid_access;
        unsigned flags,pool_type,paged_pool,nonpaged_pool;
        uint16_t name[48];
    };
    _Static_assert(sizeof(struct basic_information)==56,"Windows AMD64 OBJECT_BASIC_INFORMATION");
    _Static_assert(offsetof(struct type_information,name)==104,"Windows AMD64 OBJECT_TYPE_INFORMATION");
    if (type.bytes>=sizeof(type.name) || (type.bytes&1)) return 0xc000000d;
    unsigned required=cls==0 ? sizeof(struct basic_information) :
        offsetof(struct type_information,name)+(section ? sizeof(u"Section") : file ? sizeof(u"File") : type.bytes+2);
    if (used && !guest_can_access(used,4,WRITE)) return 0xc0000005;
    if (length>=required && !guest_can_access(out,required,WRITE)) return 0xc0000005;
    if (used) guest_write(used,&required,4);
    if (length<required) return 0xc0000004;
    if (cls==0) {
        struct basic_information info={.attributes=values[3],
            .access=values[0],.handles=values[1],.pointers=values[2]};
        guest_write(out,&info,sizeof(info));
    } else {
        struct type_information info={
            .length=type.bytes,.max_length=type.bytes+2,.buffer=out+offsetof(struct type_information,name),
            .objects=values[0],.handles=values[1],.max_objects=values[2],.max_handles=values[3],
            .read_access=type.read,.write_access=type.write,.execute_access=type.execute,
            .all_access=type.all,.valid_access=type.valid
        };
        if (section) {
            info.length=14;
            info.max_length=16;
            info.read_access=0x20005;
            info.write_access=0x20002;
            info.execute_access=0x20008;
            info.all_access=0xf001f;
            info.valid_access=0x1f001f;
            __builtin_memcpy(info.name,u"Section",sizeof(u"Section"));
        } else if (file) {
            info.length=8;
            info.max_length=10;
            info.read_access=0x120089;
            info.write_access=0x120116;
            info.execute_access=0x1200a0;
            info.all_access=info.valid_access=0x1f01ff;
            __builtin_memcpy(info.name,u"File",sizeof(u"File"));
        } else __builtin_memcpy(info.name,type.name,type.bytes);
        guest_write(out,&info,required);
    }
    return 0;
}
/* Only the browser broker sees a Wasm view of the section. A guest
 * supplies a process handle and a section handle, never frame addresses. */
uint32_t broker_section(unsigned process,unsigned handle,void *frames,size_t size,unsigned *info)
{
    return process_request(process?RPC_SECTION_IMPORT:RPC_SECTION_PUBLISH,handle,process,
                           frames,(const void *)(uintptr_t)size,info);
}
unsigned broker_section_closures(unsigned *handles)
{
    return process_request(RPC_SECTION_REAP,0,0,NULL,NULL,handles);
}
__attribute__((import_module("browser"),import_name("namedPipe")))
int named_pipe(unsigned action,unsigned root,uint64_t name,unsigned chars,unsigned access,
               unsigned flags,unsigned inbound,unsigned outbound,unsigned instances,unsigned timeout);
static uint32_t pipe_result(int value,uint64_t output) {
    if (value>0) {
        uint64_t handle=(unsigned)value;
        guest_write(output,&handle,8);
        return 0;
    }
    switch (-value) {
    case 2: return 0xc0000034;
    case 3: return 0xc000003a;
    case 4: return 0xc000011f;
    case 5: return 0xc0000022;
    case 6: return 0xc0000008;
    case 50: return 0xc00000bb;
    case 123: return 0xc0000033;
    case 183: return 0xc0000035;
    case 231: return 0xc00000ae;
    default: return 0xc000000d;
    }
}

static unsigned open_guest_client(unsigned thread,uintptr_t output,unsigned access,uintptr_t attributes,
                                  uintptr_t client)
{
    struct { uint64_t length,root,name,flags,descriptor,qos; } attr;
    struct { uint64_t process,thread; } id;
    if (!guest_can_access(output,8,WRITE) || !guest_can_access(attributes,sizeof(attr),READ) ||
        !guest_can_access(client,sizeof(id),READ)) return 0xc0000005;
    guest_read(&attr,attributes,sizeof(attr));
    guest_read(&id,client,sizeof(id));
    if ((unsigned)attr.length!=sizeof(attr) || attr.name || attr.root) return 0xc0000030;
    if ((unsigned)attr.flags&~0x42u) return 0xc00000bb;
    if (id.process>UINT32_MAX || (thread ? (!id.thread || id.thread>UINT32_MAX) : !id.process))
        return 0xc000000b; /* STATUS_INVALID_CID */
    unsigned flags=attr.flags&2,result[4]={0};
    unsigned op=thread ? (flags ? RPC_OPEN_INHERITABLE_THREAD : RPC_OPEN_THREAD) :
                         (flags ? RPC_OPEN_INHERITABLE_PROCESS : RPC_OPEN_PROCESS);
    unsigned status=process_request(op,thread ? id.thread : id.process,access,NULL,NULL,result);
    if (status) return status;
    if (thread && id.process && result[1]!=id.process) {
        process_request(RPC_NATIVE_OBJECT_CLOSE,result[0],0,NULL,NULL,result);
        return 0xc000000b;
    }
    uint64_t handle=result[0];
    guest_write(output,&handle,8);
    return 0;
}

static unsigned duplicate_guest_object(uint64_t source_process,uint64_t source,uint64_t target_process,
                                      uintptr_t output,unsigned access,unsigned attributes,unsigned options)
{
    if (options&~3u || attributes&~2u) return 0xc00000bb;
    if ((source_process!=UINT64_MAX && source_process>UINT32_MAX) ||
        (target_process!=UINT64_MAX && target_process>UINT32_MAX)) return 0xc0000008;
    if (!guest_can_access(output,8,WRITE)) return 0xc0000005;
    if (source_process==UINT64_MAX && target_process==UINT64_MAX &&
        (source&~GUEST_TOKEN_MASK)==GUEST_TOKEN_TAG)
        return duplicate_guest_token_handle(source,output,access,attributes,options);
    if (target_process!=UINT64_MAX || DISK_HANDLE(source) ||
        (source_process!=UINT64_MAX && (PIPE_HANDLE(source) || (source&~GUEST_SECTION_MASK)==GUEST_SECTION_TAG)) ||
        (source_process==UINT64_MAX && source<=UINT32_MAX &&
        !PIPE_HANDLE(source) && (source&~GUEST_SECTION_MASK)!=GUEST_SECTION_TAG && options!=2)) {
        if (source>UINT32_MAX) return 0xc0000008;
        unsigned values[4]={source_process,access,attributes,options};
        unsigned status=process_request(RPC_DUP_HANDLE,source,target_process,NULL,NULL,values);
        uint64_t duplicated=values[0];
        if (source_process==UINT64_MAX && (options&1) && (source&~GUEST_SECTION_MASK)==GUEST_SECTION_TAG)
            close_guest_section(source);
        if (!status) guest_write(output,&duplicated,8);
        return status;
    }
    if (source_process!=UINT64_MAX) {
        if (!source_process || source_process>UINT32_MAX || source>UINT32_MAX) return 0xc0000008;
        if (options!=2 || attributes) return 0xc00000bb;
        if (!guest_can_access(output,8,WRITE)) return 0xc0000005;
        unsigned result[4]={0};
        unsigned status=process_request(RPC_DUP_SOURCE_EVENT,source_process,source,NULL,NULL,result);
        uint64_t object=result[0];
        if (!status) guest_write(output,&object,8);
        return status;
    }
    if (PIPE_HANDLE(source)) {
        if ((options&~3u) || (attributes&~2u)) return 0xc00000bb;
        if (!guest_can_access(output,8,WRITE)) return 0xc0000005;
        return pipe_result(named_pipe(2,source,0,0,access,options|((attributes&2)<<1),0,0,0,0),output);
    }
    if ((source&~GUEST_SECTION_MASK)==GUEST_SECTION_TAG) {
        return duplicate_guest_section(source,output,access,attributes,options);
    }
    if ((options&~2u) || (attributes&~2u)) return 0xc00000bb;
    const unsigned self=source==UINT64_MAX;
    const unsigned thread=source==UINT64_MAX-1;
    if (!self && !thread && (source>UINT32_MAX || options!=2)) return 0xc00000bb;
    if (!guest_can_access(output,8,WRITE)) return 0xc0000005;
    unsigned values[4]={0};
    unsigned status;
    if (thread) {
        /* DUPLICATE_SAME_ACCESS on the calling thread's pseudo-handle grants THREAD_ALL_ACCESS. */
        unsigned op=attributes ? RPC_OPEN_INHERITABLE_THREAD : RPC_OPEN_THREAD;
        status=process_request(op,active->tid,options ? 0x10000000u : access,NULL,NULL,values);
    } else if (self) {
        status=process_request(RPC_DUP_PROCESS_SELF,options ? 0x1fffffu : access,attributes,NULL,NULL,values);
    } else status=process_request(RPC_DUP_LOCAL_OBJECT,source,attributes,NULL,NULL,values);
    uint64_t handle=values[0];
    if (!status) guest_write(output,&handle,8);
    return status;
}

static uint32_t native_sync_object(unsigned kind,uintptr_t output,unsigned access,uintptr_t attributes,unsigned initial,unsigned max)
{
    if (!guest_can_access(output,8,WRITE)) return 0xc0000005;
    struct native_unicode_arg name={0};
    unsigned root=0, flags=0;
    if (attributes) {
        struct { uint32_t length,pad; uint64_t root, object; uint32_t flags,pad2; uint64_t security,qos; } a;
        if (!guest_can_access(attributes,sizeof(a),READ)) return 0xc0000005;
        guest_read(&a,attributes,sizeof(a));
        if (a.length!=sizeof(a) || a.root>UINT32_MAX || a.security || a.qos || (a.flags&~0xc2u))
            return 0xc00000bb;
        if (a.object && !read_native_unicode(a.object,&name)) return 0xc0000005;
        root=a.root; flags=a.flags;
    }
    unsigned values[4]={0};
    unsigned status=request_native_sync(kind,root,access,flags,initial,max,name.address,name.length/2,values);
    uint64_t handle=values[0];
    if ((int32_t)status>=0) guest_write(output,&handle,8);
    return status;
}
static uint32_t native_open_base_directory(uintptr_t output, unsigned access, uintptr_t attributes)
{
    struct { uint32_t length,pad; uint64_t root, object; uint32_t flags,pad2; uint64_t security,qos; } a;
    struct native_unicode_arg name;
    if (!guest_can_access(output,8,WRITE) || !guest_can_access(attributes,sizeof(a),READ)) return 0xc0000005;
    guest_read(&a,attributes,sizeof(a));
    if (a.length!=sizeof(a) || a.root || a.security || a.qos || (a.flags&~0x40u)) return 0xc00000bb;
    if (!read_native_unicode(a.object,&name)) return 0xc0000005;
    static const char directory[]="\\BaseNamedObjects";
    if (name.length!=2*(sizeof(directory)-1)) return 0xc0000034;
    uint16_t text[sizeof(directory)-1];
    guest_read(text,name.address,sizeof(text));
    for (unsigned i=0;i<sizeof(directory)-1;++i) {
        unsigned left=text[i],right=(unsigned char)directory[i];
        if (a.flags&0x40) {
            if (left>='A' && left<='Z') left+='a'-'A';
            if (right>='A' && right<='Z') right+='a'-'A';
        }
        if (left!=right) return 0xc0000034;
    }
    unsigned values[4]={0};
    unsigned status=process_request(RPC_OPEN_BASE_DIRECTORY,access,0,NULL,NULL,values);
    uint64_t handle=values[0];
    if (!status) guest_write(output,&handle,8);
    return status;
}

uint32_t validate_guest_section_directory(uint64_t root,unsigned creating)
{
    if (root>UINT32_MAX) return 0xc0000008;
    unsigned values[4]={0};
    return process_request(RPC_OPEN_BASE_DIRECTORY,root,creating ? 1 : 2,NULL,NULL,values);
}
static uint32_t native_create_event(uintptr_t output, uint32_t access, uintptr_t attributes,
                                    uint32_t type, uint8_t initial)
{
    if (!guest_can_access(output,8,WRITE)) return 0xc0000005;
    if (type > 1) return 0xc000000d;
    unsigned flags=(type==0 ? 1u : 0u) | (initial ? 2u : 0u);
    if (attributes) {
        struct { uint64_t size,root,name,flags,security,qos; } a;
        if (!guest_can_access(attributes,sizeof(a),READ)) return 0xc0000005;
        guest_read(&a,attributes,sizeof(a));
        if ((uint32_t)a.size!=sizeof(a)) return 0xc000000d;
        if (a.name) return native_sync_object(3,output,access,attributes,type==0,!!initial);
        if (a.root || a.qos || ((uint32_t)a.flags & ~2u)) return 0xc00000bb;
        if (a.security) {
            uint32_t status=validate_guest_object_descriptor(a.security,0);
            if (status) return status;
        }
        if (a.flags & 2) flags|=4;
    }
    unsigned values[4]={0};
    unsigned status=process_request(RPC_EVENT_CREATE,access,flags,NULL,NULL,values);
    uint64_t handle=values[0];
    if (!status) guest_write(output,&handle,sizeof(handle));
    return status;
}

static uint32_t native_change_event(uint64_t handle, uintptr_t previous, int set)
{
    if (handle>UINT32_MAX) return 0xc0000008;
    if (previous && !guest_can_access(previous,4,WRITE)) return 0xc0000005;
    return process_call(RPC_EVENT_CHANGE,handle,set,0,0,previous);
}

static uint32_t native_release_sync(uint64_t handle, unsigned count, uintptr_t previous, unsigned request)
{
    if (handle>UINT32_MAX) return 0xc0000008;
    if (previous && !guest_can_access(previous,4,WRITE)) return 0xc0000005;
    return process_call(request,handle,count,0,0,previous);
}

static uint64_t enter_guest_callback(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t enter_guest_with_stack(uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,unsigned);
__attribute__((import_module("browser"),import_name("userApc")))
unsigned user_apc(unsigned handle,uint64_t routine,uint64_t a,uint64_t b,uint64_t c,uint64_t *out);

static uint32_t dispatch_wait_apcs(uint32_t status)
{
    if (status==0xc0) { /* STATUS_USER_APC / WAIT_IO_COMPLETION */
        uint64_t args[4];
        while (user_apc(0,0,0,0,0,args))
            enter_guest_callback(args[0],args[1],args[2],args[3],0);
    }
    return status;
}

__attribute__((import_module("browser"),import_name("nativeWaitMultiple")))
unsigned native_wait_multiple(unsigned count,const uint32_t *handles,unsigned mode,unsigned alertable,int64_t timeout);

static uint32_t wait_on_native_handles(unsigned count,const uint32_t *objects,unsigned mode,
                                      unsigned alertable,uintptr_t timeout)
{
    int64_t deadline=INT64_MAX;
    if (timeout) {
        if (!guest_can_access(timeout,8,READ)) return 0xc0000005;
        guest_read(&deadline,timeout,8);
    }
    return dispatch_wait_apcs(native_wait_multiple(count,objects,mode,alertable,deadline));
}

/* The two sign-extended pseudo handles refer to the calling process
 * and thread. Reject unrelated wide values before narrowing for Wine. */
static int native_wait_handle(uint64_t handle)
{
    return handle<0xfffffffau || handle>=UINT64_MAX-1;
}

static uint32_t native_wait_single(uint64_t handle, uint8_t alertable, uintptr_t timeout)
{
    if (!native_wait_handle(handle)) return 0xc0000008;
    uint32_t object=handle;
    return wait_on_native_handles(1,&object,NATIVE_WAIT_ANY,alertable,timeout);
}

static uint32_t wait_for_native_objects(unsigned count,uintptr_t handles,unsigned type,unsigned alertable,
                                        uintptr_t timeout)
{
    uint64_t guest_handles[64];
    uint32_t objects[64];
    if (!count || count>64) return 0xc00000ef;
    if (type>1) return 0xc00000f1;
    if (!guest_can_access(handles,count*sizeof(guest_handles[0]),READ)) return 0xc0000005;
    guest_read(guest_handles,handles,count*sizeof(guest_handles[0]));
    for (unsigned i=0;i<count;++i) {
        /* NtWaitForMultipleObjects rejects pseudo handles even when the
         * caller supplies a one-element list. */
        if (guest_handles[i]>=0xfffffffau) return 0xc0000008;
        objects[i]=guest_handles[i];
    }
    return wait_on_native_handles(count,objects,type==0 ? NATIVE_WAIT_ALL : NATIVE_WAIT_ANY,alertable,timeout);
}

static uint32_t signal_and_wait_for_native_object(uint64_t signal,uint64_t wait,unsigned alertable,uintptr_t timeout)
{
    if (!signal || signal>UINT32_MAX || (wait>UINT32_MAX && wait<UINT64_MAX-1))
        return 0xc0000008;
    const uint32_t objects[]={signal,wait};
    return wait_on_native_handles(2,objects,NATIVE_WAIT_SIGNAL_AND_WAIT,alertable,timeout);
}
WINE_IMPORT("RtlEnterCriticalSection") unsigned enter_cs(uintptr_t);
WINE_IMPORT("RtlLeaveCriticalSection") unsigned leave_cs(uintptr_t);
WINE_IMPORT("RtlInitializeCriticalSectionEx") unsigned rtl_initialize_critical_section_ex(uintptr_t,unsigned,unsigned);
static unsigned initialize_guest_critical_section_ex(uint64_t target,unsigned spin,unsigned flags)
{
    enum { amd64_cs_size = 40, no_debug_info = 0x01000000, force_debug_info = 0x10000000 };
    /* RTL_CRITICAL_SECTION_ALL_FLAG_BITS reserves only the high byte.
     * As on Windows, low bits must not leave the caller's lock uninitialized. */
    if (flags & 0xff000000u & ~(no_debug_info|force_debug_info)) return 0xc00000bb; /* STATUS_NOT_SUPPORTED */
    if ((target & 7) || !guest_can_access(target,amd64_cs_size,READ|WRITE))
        return 0xc0000005; /* STATUS_ACCESS_VIOLATION */
    return rtl_initialize_critical_section_ex(target,spin,flags);
}
/* Called only after the guest process parameters exist. Snapshot them under
 * the same PEB lock used by the guest setter; this buffer belongs to the
 * active worker thread and is not persistent directory state. */
EXPORT("snapshotCurrentDirectory") const uint16_t *snapshot_current_directory(void) {
    const uintptr_t peb=current_peb();
    uintptr_t params=0, lock=0;
    if (!peb || !guest_can_access(peb+GUEST_PEB_FAST_LOCK,sizeof(lock),READ) ||
        !guest_can_access(peb+GUEST_PEB_PROCESS_PARAMETERS,sizeof(params),READ)) return NULL;
    guest_read(&lock,peb+GUEST_PEB_FAST_LOCK,sizeof(lock));
    guest_read(&params,peb+GUEST_PEB_PROCESS_PARAMETERS,sizeof(params));
    if (!params || !lock || !guest_can_access(lock,40,READ|WRITE) || enter_cs(lock)) return NULL;
    struct native_unicode_arg dir;
    uint16_t *out=active->cwd_snapshot;
    const int valid=read_native_unicode(params+GUEST_PARAMETERS_CURRENT_DIRECTORY,&dir) &&
        dir.length>=6 && dir.length<sizeof(active->cwd_snapshot);
    if (valid) {
        guest_read(out,dir.address,dir.length);
        out[dir.length/2]=0;
    }
    leave_cs(lock);
    return valid ? out : NULL;
}

WINE_IMPORT("CreateThread") uintptr_t create_thread(uint64_t,uint64_t,uint64_t,uint64_t,unsigned,uint64_t);
WINE_IMPORT("CreateRemoteThreadEx") uintptr_t create_self_thread(uintptr_t,uintptr_t,size_t,uintptr_t,uintptr_t,unsigned,uintptr_t,uintptr_t);
WINE_IMPORT("GetExitCodeThread") int get_thread_code(uint64_t,uint64_t);
WINE_IMPORT("init_guest_thread") void init_guest_thread(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,unsigned,unsigned);
__attribute__((import_module("browser"),import_name("registerThread")))
extern void register_thread(struct guest_thread *state,unsigned tid,uintptr_t native_stack,uintptr_t wine_stack);

#ifdef EXECUTE_PULMU_CPU
/* Published once on the first additional thread. The table contains
 * no guest mappings or pointers to a worker's private decoder. The
 * low bits carry a set mask for engine/cache.wat. A zero word keeps
 * the CPU local on single-threaded processes and allocation failure. */
static uint64_t pulmu_decode_table;
EXPORT("pulmuDecodeControl") uint64_t pulmu_decode_control(void)
{
    return (uintptr_t)&pulmu_decode_table;
}

static void pulmu_share_decoder(void)
{
    enum { SETS = 128, SET_BYTES = 3 * PAGE };
    if (__atomic_load_n(&pulmu_decode_table,__ATOMIC_RELAXED)) return;
    void *table=vm_frames(SETS*SET_BYTES);
    if (table) __atomic_store_n(&pulmu_decode_table,(uintptr_t)table|(SETS-1),__ATOMIC_RELEASE);
}
#endif

static void release_thread_memory(struct guest_thread *t)
{
    size_t size = 0;
    uintptr_t addr = t->teb;
    if (wine_vm_call(VM_FREE,UINTPTR_MAX,&addr,&size,0,0x8000,0,NULL)) __builtin_trap();
    if (t->stack_bottom) {
        size=0;
        addr=t->stack_bottom;
        if (wine_vm_call(VM_FREE,UINTPTR_MAX,&addr,&size,0,0x8000,0,NULL)) __builtin_trap();
    }
}
EXPORT("new_guest_thread") uint32_t new_guest_thread(size_t reserve, size_t commit, uintptr_t start, uintptr_t arg,
                                                     unsigned flags, uintptr_t id, uintptr_t output, uintptr_t teb_out,
                                                     uint64_t affinity)
{
    if (!start || (affinity & ~process_affinity)) return 0xc000000d;
    if (!commit) commit=image_stack_commit;
    size_t stack_size=stack_reservation(reserve ? reserve : image_stack_reserve,commit);
    if (!stack_size) return 0xc000000d;
    /* The TEB and Wine shadow stack have their own allocation. */
    size_t size = 0x4000 + 32768;
    uintptr_t allocation = 0;
    unsigned status = wine_vm_call(VM_ALLOC,UINTPTR_MAX,&allocation,&size,0,0x3000,4,NULL);
    if (status) return status;
    begin_mapping();
    struct worker_thread *worker = vm_frames(WORKER_BYTES);
    end_mapping();
    if (!worker) {
        size_t release = 0;
        wine_vm_call(VM_FREE,UINTPTR_MAX,&allocation,&release,0,0x8000,0,NULL);
        return 0xc0000017;
    }
    struct guest_thread *t = &worker->state;
    t->teb = allocation;
    status=allocate_guest_stack(&t->stack_bottom,stack_size,commit,&t->stack_limit);
    unsigned ids[4] = {0};
    if (!status) status = process_request(RPC_THREAD_CREATE, flags, 0, NULL,NULL,ids);
    if (status) {
        release_thread_memory(t);
        begin_mapping();
        vm_release_frames(worker,WORKER_BYTES);
        end_mapping();
        return status;
    }
    t->pid = active->pid;
    t->tid = ids[1];
    t->stack_top=t->stack_bottom+stack_size;
    init_guest_thread(allocation,current_peb(),t->stack_bottom,t->stack_limit,t->stack_top,t->pid,t->tid);
    cpu_load_segment(&t->context,1,0x33);
    cpu_load_segment(&t->context,2,0x2b);
    cpu_load_segment(&t->context,0,0x2b);
    cpu_load_segment(&t->context,3,0x2b);
    t->context.gs_base = allocation;
    process_write_flags(&t->context,0x202);
    init_fp_state(&t->context);
#ifdef EXECUTE_PULMU_CPU
    cpu_init((process_cpu *)t->processor.storage);
#endif
    t->context.rip = start;
    t->context.gpr[1] = arg;
    t->context.gpr[4] = t->stack_top-40;
    *(uint64_t *)vm_host(t->context.gpr[4]) = gates;
    uint64_t handle = ids[0];
    guest_write(output,&handle,8);
    guest_write(teb_out,&allocation,sizeof(allocation));
    if (id) guest_write(id,&t->tid,4);
    t->affinity=affinity ? affinity : process_affinity;
    t->ideal_processor=64;
    begin_mapping();
#ifdef EXECUTE_PULMU_CPU
    pulmu_share_decoder();
#endif
    t->next=main_thread.next;
    main_thread.next=t;
    end_mapping();
    register_thread(t,t->tid,(uintptr_t)(worker->native_stack+sizeof(worker->native_stack)),allocation+size);
    return 0;
}
/* The Worker holds the mapping writer lock until this call has returned on
 * its native stack. Only then can another allocator reuse these pages. */
EXPORT("freeThread") void free_thread(void) {
    struct guest_thread *t = active;
    struct guest_thread **thread=&main_thread.next;
    while (*thread && *thread!=t) thread=&(*thread)->next;
    if (*thread) *thread=t->next;
    if (t->thread_token) assign_guest_thread_token(0,&t->impersonation_level);
    release_thread_memory(t);
#ifndef EXECUTE_PULMU_CPU
    if (t->pulmu) pulmu_free(t->pulmu);
#endif
    vm_release_frames(t,WORKER_BYTES);
#ifndef EXECUTE_PULMU_CPU
    /* No reader can be scanning the list under the mapping writer lock. */
    struct execution_cpu **link = &cpu_list;
    while (*link != &first_cpu) {
        struct execution_cpu *entry = *link;
        if (!entry->busy) {
            *link = entry->next;
            vm_release_frames(entry,CPU_BYTES);
            break;
        }
        link = &entry->next;
    }
#endif
}

__attribute__((import_module("browser"),import_name("yieldCpu"))) void yield_cpu(void);
__attribute__((import_module("browser"),import_name("pollMapping"))) void poll_mapping(void);
/* Shared with ProcessExecution. A mapping writer holds -1.
 * Pulmu can convert the sole active reader to -2 for one CPU chain.
 * A waiter marks that exclusive reader as -3 before sleeping. */
struct mapping_control { int32_t readers, writers, exiting_tid; };
static struct mapping_control mapping;
EXPORT("mappingControl") struct mapping_control *mapping_control(void) { return &mapping; }

static void mapping_checkpoint(void) {
    if (__atomic_load_n(&mapping.writers,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&mapping.exiting_tid,__ATOMIC_ACQUIRE)) poll_mapping();
}
EXPORT("pollWine") void poll_wine(void) {
    if (!(++active->wine_polls & 255)) mapping_checkpoint();
}
#ifndef EXECUTE_PULMU_CPU
static struct execution_cpu *try_cpu(void) {
    for (struct execution_cpu *entry=cpu_list; entry; entry=entry->next) {
        if (!__atomic_exchange_n(&entry->busy,1,__ATOMIC_ACQUIRE)) return entry;
    }
    return NULL;
}

static struct execution_cpu *acquire_cpu(void) {
    struct execution_cpu *entry = try_cpu();
    if (entry) return entry;

    /* Simultaneous x86 execution needs another cache. Structural changes
     * use the mapping lock. The successful fast path needs only one atomic. */
    begin_mapping();
    entry = vm_frames(CPU_BYTES);
    if (entry) {
        process_cpu *cpu = (process_cpu *)entry->storage;
        cpu_init(cpu);
        cpu_set_root(cpu,vm_root());
        entry->flush_end = 0;
        entry->busy = 1;
        entry->next = cpu_list;
        cpu_list = entry;
    } else {
        entry = try_cpu();
    }
    end_mapping();
    /* Under memory pressure an existing cache becomes available at the next
     * execution boundary. No thread keeps a cache across a wait. */
    while (!entry) {
        yield_cpu();
        entry = try_cpu();
    }
    return entry;
}
#endif

#ifdef EXECUTE_PULMU_CPU
#include "pulmu-cpu.h"
#else
extern unsigned execute_x64_run(process_cpu *, process_regs *, uint64_t *tsc_offset);
#endif
__attribute__((import_module("browser"), import_name("cpuEntropy")))
extern unsigned cpu_entropy(uint64_t *value);

/* Called from the page walker before caching any translation of a section.
 * Even a private mapping can be shared by a later DuplicateHandle. Drop
 * these translations before releasing the broker lease so a JIT hit in a
 * later slice cannot bypass the next acquisition. */
void execute_section_access(process_cpu *cpu,uint64_t va,uint64_t host,unsigned write)
{
    struct execution_cpu *entry=(void *)((char *)cpu-__builtin_offsetof(struct execution_cpu,storage));
#ifdef EXECUTE_PULMU_CPU
    /* Pulmu excludes section mappings from its private cache. Only
     * remember to close this lease after the current invocation. */
    (void)va;
    entry->section_count=1;
#else
    if (entry->section_count<64) entry->section_pages[entry->section_count++]=va;
    else entry->section_count=65;
#endif
    section_access(host>>12,write ? SECTION_WRITE : SECTION_READ);
}

static void release_section_pages(struct execution_cpu *entry,process_cpu *cpu)
{
#ifdef EXECUTE_PULMU_CPU
    (void)entry;
#else
    if (entry->section_count>64) cpu_flush(cpu,0,UINT64_C(1)<<48);
    else for (unsigned i=0;i<entry->section_count;i++) {
        uint64_t page=entry->section_pages[i];
        cpu_flush(cpu,page,page+PAGE);
    }
#endif
    section_access(0,SECTION_COMMIT);
#ifdef EXECUTE_PULMU_CPU
    /* A later lease may import writes from a different process. Reacquire
     * the section before executing any previously fetched instruction. */
    if (cpu->section_code) {
        cpu->section_code=0;
        pulmu_code_changed();
    }
#endif
}

__attribute__((import_module("browser"), import_name("surfaceOpen"))) unsigned surface_open(uint64_t title,int w,int h,uint64_t cls,uint64_t menu,int width,unsigned style,unsigned ex,unsigned owner,int x,int y,unsigned *error);
__attribute__((import_module("browser"), import_name("registerClass"))) unsigned register_class(uint64_t name,uint64_t proc,unsigned ansi);
__attribute__((import_module("browser"), import_name("windowUserData")))
unsigned window_user_data(unsigned hwnd,unsigned write,uint64_t candidate,uint64_t *out);
__attribute__((import_module("browser"), import_name("guiRequest"))) unsigned gui_request(unsigned hwnd,unsigned op,unsigned arg,uint64_t reply);
__attribute__((import_module("browser"), import_name("surfacePresent"))) void surface_present(unsigned hwnd,uint64_t pixels,uint64_t size);
WINE_IMPORT("RtlCreateHeap") uintptr_t create_heap(unsigned,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
WINE_IMPORT("ExecuteDestroyGuestHeap") uintptr_t destroy_guest_heap(uintptr_t);

static uintptr_t create_rtl_heap(unsigned flags,uintptr_t base,uintptr_t reserve,uintptr_t commit,
                                 uintptr_t lock,uintptr_t params)
{
    if(lock) return 0;
    if(!base) return params ? 0 : create_heap(flags,0,reserve,commit,0,0);

    /* Caller-backed regions are already committed. Keep Wine's fixed heap
       inside the view and reject custom commit routines and tuning. */
    if(flags & ~1u) return 0; /* HEAP_NO_SERIALIZE */
    if(params) {
        uint64_t p[12];
        if(!guest_can_access(params,sizeof(p),READ)) return 0;
        guest_read(p,params,sizeof(p));
        if((uint32_t)p[0]!=sizeof(p) || p[1] || p[2] || p[3] || p[4] || p[5] || p[6] ||
           p[9] || p[10] || p[11]) return 0;
        if((commit && p[7] && commit!=p[7]) || (reserve && p[8] && reserve!=p[8])) return 0;
        if(!commit) commit=p[7];
        if(!reserve) reserve=p[8];
    }
    if(commit && reserve && commit!=reserve) return 0;
    uintptr_t size=claim_borrowed_heap(base,reserve ? reserve : commit);
    if(!size) return 0;
    uintptr_t heap=create_heap(flags,base,size,size,0,0);
    if(!heap) release_borrowed_heap(base);
    return heap;
}
__attribute__((import_module("browser"),import_name("ticks"))) extern uint64_t display_ticks(void);
__attribute__((import_module("browser"),import_name("audioBuffer"))) extern unsigned display_audio(unsigned,uint64_t);
WINE_IMPORT("RtlSetLastWin32Error") void set_error(unsigned);
__attribute__((import_module("browser"),import_name("fileOpen"))) int file_open(uint64_t path,int format,unsigned access,unsigned share,unsigned mode,unsigned *last_error);

enum { THREAD_AFFINITY_CLASS=4, THREAD_IDEAL_CLASS=13, THREAD_PRIORITY_BOOST_CLASS=14, THREAD_GROUP_CLASS=30,
       THREAD_NAME_INFORMATION_CLASS=38, THREAD_DYNAMIC_CODE_POLICY_CLASS=42 };

/* Thread scheduling is virtual. Resolve real handles through Wine before
 * looking up the matching worker. The mapping lock protects its lifetime. */
static unsigned resolve_thread_target(uint64_t handle, unsigned op, unsigned set, struct guest_thread **target)
{
    if (handle==UINT64_MAX-1) {
        *target=active;
        return 0;
    }
    if (handle>UINT32_MAX) return 0xc0000008;
    unsigned values[4];
    unsigned status=process_request(op,handle,set,NULL,NULL,values);
    if (status) return status;
    begin_mapping();
    for (struct guest_thread *t=&main_thread;t;t=t->next) {
        if (t->tid==values[0]) {
            *target=t;
            return 0;
        }
    }
    end_mapping();
    return 0xc000004b; /* STATUS_THREAD_IS_TERMINATING */
}
static unsigned scheduling_target(uint64_t handle, unsigned set, struct guest_thread **target)
{
    return resolve_thread_target(handle,RPC_THREAD_SCHEDULING_TARGET,set,target);
}

#include "thread-context.h"

struct guest_thread_name {
    uint16_t length, capacity;
    uint32_t padding;
    uint64_t buffer;
};

static uint32_t query_thread_information(uint64_t handle, unsigned kind, uint64_t buffer,
                                        unsigned size, uint64_t returned)
{
    if (kind==29) /* ThreadWow64Context */
        return wow64_thread_context(handle,buffer,size,returned,0);
    if (kind==THREAD_PRIORITY_BOOST_CLASS) {
        unsigned values[4],needed=sizeof(uint32_t);
        if (size!=needed) return 0xc0000004;
        if (handle>UINT32_MAX && handle!=UINT64_MAX-1) return 0xc0000008;
        if (!guest_can_access(buffer,needed,WRITE) ||
            (returned && !guest_can_access(returned,4,WRITE))) return 0xc0000005;
        unsigned status=process_request(RPC_GET_THREAD_BOOST,handle,0,NULL,NULL,values);
        if (status) return status;
        guest_write(buffer,values,needed);
        if (returned) guest_write(returned,&needed,4);
        return 0;
    }
    if (kind==THREAD_DYNAMIC_CODE_POLICY_CLASS) {
        const uint32_t policy=0,required=sizeof(policy);
        if (size!=required) return 0xc0000004; /* STATUS_INFO_LENGTH_MISMATCH */
        if (!guest_can_access(buffer,required,WRITE) ||
            (returned && !guest_can_access(returned,sizeof(required),WRITE))) return 0xc0000005;
        if (handle!=UINT64_MAX-1) {
            if (handle>UINT32_MAX) return 0xc0000008;
            const unsigned status=gui_request(handle,GUI_VALIDATE_THREAD_POLICY_QUERY,0,0);
            if (status) return status;
        }
        /* No guest process permits dynamic-code thread opt-out. */
        guest_write(buffer,&policy,sizeof(policy));
        if (returned) guest_write(returned,&required,sizeof(required));
        return 0;
    }
    if (kind!=THREAD_NAME_INFORMATION_CLASS) {
        struct guest_thread *t;
        unsigned status=scheduling_target(handle,0,&t);
        if (status) return status;
        uint64_t mask=__atomic_load_n(&t->affinity,__ATOMIC_RELAXED);
        unsigned pid=t->pid,tid=t->tid;
        uintptr_t teb=t->teb;
        if (handle!=UINT64_MAX-1) end_mapping();
        return query_guest_thread_information(mask,kind,buffer,size,returned,teb,pid,tid);
    }
    if (handle>UINT32_MAX && handle!=UINT64_MAX-1) return 0xc0000008;
    if (returned && !guest_can_access(returned,4,WRITE)) return 0xc0000005;
    unsigned capacity=buffer && size>=sizeof(struct guest_thread_name) ?
        (size-sizeof(struct guest_thread_name))&~1u : 0;
    if (capacity>65534) capacity=65534;
    if (buffer && size>=sizeof(struct guest_thread_name) &&
        !guest_can_access(buffer,sizeof(struct guest_thread_name)+capacity,WRITE)) return 0xc0000005;
    const unsigned length=gui_request(handle,GUI_THREAD_DESCRIPTION,capacity,
                                       buffer ? buffer+sizeof(struct guest_thread_name) : 0);
    if (length>65534) return length;
    const unsigned required=sizeof(struct guest_thread_name)+length;
    if (returned) guest_write(returned,&required,sizeof(required));
    if (!buffer || size<required) return 0xc0000023;
    struct guest_thread_name name={length,length,0,buffer+sizeof(name)};
    guest_write(buffer,&name,sizeof(name));
    return 0;
}

static uint32_t set_thread_information(uint64_t handle, unsigned kind, uint64_t buffer, unsigned size)
{
    if (kind==29) /* ThreadWow64Context */
        return wow64_thread_context(handle,buffer,size,0,1);
    if (kind==THREAD_PRIORITY_BOOST_CLASS) {
        unsigned values[4],disabled;
        if (size!=sizeof(disabled)) return 0xc000000d;
        if (handle>UINT32_MAX && handle!=UINT64_MAX-1) return 0xc0000008;
        if (!guest_can_access(buffer,size,READ)) return 0xc0000005;
        guest_read(&disabled,buffer,size);
        return process_request(RPC_SET_THREAD_BOOST,handle,!!disabled,NULL,NULL,values);
    }
    if (kind==THREAD_AFFINITY_CLASS || kind==THREAD_GROUP_CLASS || kind==THREAD_IDEAL_CLASS) {
        struct { uint64_t mask, group_and_reserved; } group={0};
        unsigned ideal=64;
        unsigned needed=kind==THREAD_IDEAL_CLASS ? 4 : kind==THREAD_AFFINITY_CLASS ? 8 : 16;
        if (size!=needed) return 0xc0000004;
        if (!guest_can_access(buffer,size,READ)) return 0xc0000005;
        if (kind==THREAD_IDEAL_CLASS) {
            guest_read(&ideal,buffer,size);
            if (ideal>64 || (ideal<64 && !(process_affinity & (UINT64_C(1)<<ideal)))) return 0xc000000d;
        } else {
            guest_read(&group,buffer,size);
            if (group.group_and_reserved || !group.mask || (group.mask & ~process_affinity)) return 0xc000000d;
        }
        struct guest_thread *t;
        unsigned status=scheduling_target(handle,1,&t);
        if (status) return status;
        if (kind==THREAD_IDEAL_CLASS)
            status=__atomic_exchange_n(&t->ideal_processor,ideal,__ATOMIC_RELAXED);
        else __atomic_store_n(&t->affinity,group.mask,__ATOMIC_RELAXED);
        if (handle!=UINT64_MAX-1) end_mapping();
        return status;
    }
    if (kind==THREAD_DYNAMIC_CODE_POLICY_CLASS) {
        uint32_t policy;
        if (handle!=UINT64_MAX-1) return 0xc000000d; /* Requires the current-thread pseudohandle. */
        if (size!=sizeof(policy)) return 0xc0000004;
        if (!guest_can_access(buffer,sizeof(policy),READ)) return 0xc0000005;
        guest_read(&policy,buffer,sizeof(policy));
        if (policy>1) return 0xc000000d;
        return policy ? 0xc0000022 : 0; /* Reset is idempotent. Opt-out is denied. */
    }
    if (kind==THREAD_NAME_INFORMATION_CLASS) {
        struct guest_thread_name name;
        if (handle>UINT32_MAX && handle!=UINT64_MAX-1) return 0xc0000008;
        if (size!=sizeof(name)) return 0xc0000004;
        if (!guest_can_access(buffer,sizeof(name),READ)) return 0xc0000005;
        guest_read(&name,buffer,sizeof(name));
        if ((name.length&1) || name.length>name.capacity) return 0xc000000d;
        if (name.length && !guest_can_access(name.buffer,name.length,READ)) return 0xc0000005;
        return gui_request(handle,GUI_THREAD_DESCRIPTION,0x80000000u|name.length,name.buffer);
    }
    if (handle!=UINT64_MAX-1 && handle>UINT32_MAX) return 0xc0000008;
    if (kind!=5) return 0xc0000003;
    if (size!=sizeof(handle)) return 0xc0000004;
    if (!guest_can_access(buffer,sizeof(handle),READ)) return 0xc0000005;
    uint64_t token;
    guest_read(&token,buffer,sizeof(token));
    if (handle==UINT64_MAX-1) return assign_guest_thread_token(token,&active->impersonation_level);
    unsigned level,result[4]={0};
    const void *data;
    unsigned status=guest_impersonation_data(token,&level,&data);
    if (status) return status;
    return process_request(RPC_SET_THREAD_TOKEN,handle,level,data,NULL,result);
}

static uint32_t native_create_file(uint64_t output,unsigned access,uint64_t attributes,uint64_t iosb,
                                  uint64_t allocation,unsigned file_attributes,unsigned share,
                                  unsigned disposition,unsigned options,uint64_t ea,unsigned ea_size,unsigned create_pipe) {
    struct { uint32_t length, pad; uint64_t root, object; uint32_t flags, pad2; uint64_t security, quality; } attr;
    struct native_unicode_arg name;
    uint64_t handle=0;
    struct { uint64_t status, information; } io={0};
    if (!guest_can_access(output,sizeof(handle),WRITE) || !guest_can_access(iosb,sizeof(io),WRITE) ||
        !guest_can_access(attributes,sizeof(attr),READ)) return 0xc0000005;
    guest_read(&attr,attributes,sizeof(attr));
    guest_write(output,&handle,sizeof(handle));
    if (attr.length != sizeof(attr) || share > 7 || disposition > 5) return 0xc000000d;
    if (!read_native_unicode(attr.object,&name)) return 0xc0000005;
    /* NT named pipes can be opened relative to the NPFS root or
     * connected through the server handle with an empty object name. */
    if (create_pipe || PIPE_HANDLE(attr.root) || (!attr.root && name.length>=18)) {
        uint16_t prefix[18];
        unsigned units=name.length/2;
        if (units>18) units=18;
        if (units) guest_read(prefix,name.address,units*2);
        for (unsigned i=0;i<units;i++) if (prefix[i]>='A' && prefix[i]<='Z') prefix[i]+=32;
        if (create_pipe || PIPE_HANDLE(attr.root) ||
            (units>=15 && !__builtin_memcmp(prefix,u"\\device\\condrv\\",30)) ||
            (units>=9 && !__builtin_memcmp(prefix,u"\\??\\pipe\\",18)) ||
            (units>=18 && !__builtin_memcmp(prefix,u"\\device\\namedpipe\\",36))) {
            if (attr.root>UINT32_MAX || (attr.flags&~0x42u) || attr.quality)
                return 0xc00000bb;
            if (attr.security) {
                /* The broker's named pipe namespace is private to a single
                 * guest identity. Require a DACL granting it full access. */
                if (!create_pipe) return 0xc00000bb;
                uint32_t status=validate_guest_object_descriptor(attr.security,1);
                if (status) return status;
            }
            unsigned flags=((attr.flags>>1)&1) | ((options&0x103e)<<16),instances=0,timeout=0;
            if (create_pipe) {
                unsigned type=stack_argument(64),read_mode=stack_argument(72),nonblock=stack_argument(80);
                instances=stack_argument(88);
                if (type>1 || read_mode>type || nonblock>1 || !instances ||
                    (instances>255 && instances!=UINT32_MAX)) return 0xc000000d;
                uint64_t interval=stack_argument(112);
                if (interval) {
                    int64_t ticks;
                    if (!guest_can_access(interval,sizeof(ticks),READ)) return 0xc0000005;
                    guest_read(&ticks,interval,sizeof(ticks));
                    if (ticks<0) timeout=(0-(uint64_t)ticks)/10000;
                }
                flags|=(type<<1)|(read_mode<<2)|(nonblock<<3)|((share&3)<<4)|((disposition==2)<<6);
            } else if (disposition!=1) return 0xc000000d;
            int value=named_pipe(create_pipe,(unsigned)attr.root,name.address,name.length/2,
                access,flags,create_pipe ? stack_argument(96) : 0,create_pipe ? stack_argument(104) : 0,
                instances,timeout);
            uint32_t status=pipe_result(value,output);
            io.status=status;
            io.information=status ? 0 : create_pipe ? 2 : 1;
            guest_write(iosb,&io,sizeof(io));
            return status;
        }
    }
    if (!name.length) return 0xc0000033;
    if (attr.root || attr.security || attr.quality || (attr.flags & ~0x42u) ||
        allocation || ea || ea_size || !disposition || (options & ~0x4071u) ||
        (disposition != 1 && (file_attributes & ~0x80u))) return 0xc00000bb;
    if ((options & 0x30u) == 0x30u || ((options & 0x30u) && !(access & 0x100000u)))
        return 0xc000000d;

    static const unsigned modes[] = { 0, 3, 1, 4, 5, 2 };
    unsigned last_error=0;
    if ((options&1) && (options&0x40)) return 0xc000000d;
    if ((options&1) && disposition!=1) return 0xc00000bb;
    /* FILE_OPEN_FOR_BACKUP_INTENT is the native counterpart to
     * FILE_FLAG_BACKUP_SEMANTICS. A file or directory may be opened
     * with the requested access under the provider's normal checks. */
    const unsigned allow_directory=(options&0x4041)==0x4000 ? 1024 : 0;
    int result=file_open(name.address,name.length/2+2,access,share,modes[disposition] |
            ((options&1)<<8) | ((options&0x30u) ? 0 : 512) | allow_directory | ((attr.flags&2) ? 2048 : 0) |
            ((options&0x103e)<<16),&last_error);
    switch (result) {
    case -2: return 0xc0000034; /* STATUS_OBJECT_NAME_NOT_FOUND */
    case -3: return 0xc000003a; /* STATUS_OBJECT_PATH_NOT_FOUND */
    case -4: return 0xc000011f; /* STATUS_TOO_MANY_OPENED_FILES */
    case -5: return 0xc0000022; /* STATUS_ACCESS_DENIED */
    case -6: return 0xc0000008; /* STATUS_INVALID_HANDLE */
    case -8: return 0xc0000017; /* STATUS_NO_MEMORY */
    case -32: return 0xc0000043; /* STATUS_SHARING_VIOLATION */
    case -50: return 0xc00000bb; /* STATUS_NOT_SUPPORTED */
    case -80: case -183: return 0xc0000035; /* STATUS_OBJECT_NAME_COLLISION */
    case -87: return 0xc000000d; /* STATUS_INVALID_PARAMETER */
    case -123: return 0xc0000033; /* STATUS_OBJECT_NAME_INVALID */
    case -267: return 0xc0000103; /* STATUS_NOT_A_DIRECTORY */
    }
    if (result <= 0) return 0xc0000001;
    handle=(unsigned)result;
    switch (disposition) {
    case 1: io.information=1; break; /* FILE_OPENED */
    case 2: io.information=2; break; /* FILE_CREATED */
    case 3: io.information=last_error == 183 ? 1 : 2; break;
    case 4: io.information=3; break; /* FILE_OVERWRITTEN */
    case 5: io.information=last_error == 183 ? 3 : 2; break;
    }
    guest_write(iosb,&io,sizeof(io));
    guest_write(output,&handle,sizeof(handle));
    return 0;
}
__attribute__((import_module("browser"),import_name("fileWrite"))) int file_write(unsigned handle,uint64_t src,unsigned count,uint64_t written,uint64_t overlapped,unsigned word_size);
__attribute__((import_module("browser"),import_name("fileRead"))) int file_read(unsigned handle,uint64_t dest,unsigned count,uint64_t bytes_read,uint64_t overlapped,unsigned word_size);
__attribute__((import_module("browser"),import_name("fileClose"))) int file_close(unsigned handle);

static int guest_file_or_console(uint64_t handle)
{
    return handle<=UINT32_MAX && ((handle & 0xc0000003u)==0x40000001u ||
                                 (handle & 0xe0000003u)==0x40000003u);
}

__attribute__((import_module("browser"),import_name("nativeReadFile")))
uint32_t browser_read_file(unsigned handle,uint64_t dest,unsigned count,uint64_t iosb,int64_t position,unsigned event);

/* Synchronous NtReadFile. The provider performs the seek and read in one
 * request, so another reader cannot move the file pointer between them. */
static uint32_t native_read_file(uint64_t handle, uint64_t event, uint64_t iosb,
                                 uint64_t data, unsigned length, uint64_t offset)
{
    int64_t position=-2; /* FILE_USE_FILE_POINTER_POSITION */
    if (!guest_file_or_console(handle)) return 0xc0000008;
    if (!guest_can_access(iosb,16,WRITE) || (length && !guest_can_access(data,length,WRITE)))
        return 0xc0000005;
    if (offset) {
        if (!guest_can_access(offset,8,READ)) return 0xc0000005;
        guest_read(&position,offset,8);
        if (position<0 && position!=-2) return 0xc000000d;
    }
    if (event>UINT32_MAX) return 0xc0000008;
    return browser_read_file(handle,data,length,iosb,position,event);
}

/* Synchronous NtWriteFile at the current file position. */
static uint32_t native_write_file(uint64_t handle, uint64_t iosb, uint64_t data, unsigned length,
                                  uint64_t offset)
{
    if (!guest_file_or_console(handle)) return 0xc0000008;
    if (!guest_can_access(iosb,16,WRITE) || (length && !guest_can_access(data,length,READ)))
        return 0xc0000005;
    if (offset) {
        int64_t position;
        if (!guest_can_access(offset,8,READ)) return 0xc0000005;
        guest_read(&position,offset,8);
        if (position!=-2) return 0xc00000bb; /* FILE_USE_FILE_POINTER_POSITION */
    }
    uint64_t zero=0;
    guest_write(iosb+8,&zero,8);
    uint64_t status;
    switch (file_write(handle,data,length,iosb+8,0,8)) {
    case 0: status=0; break;
    case 5: status=0xc0000022; break;
    case 6: status=0xc0000008; break;
    case 8: status=0xc0000017; break;
    case 87: status=0xc000000d; break;
    case 109: status=0xc000014b; break;
    case 112: status=0xc000007f; break;
    default: status=0xc0000001; break;
    }
    guest_write(iosb,&status,8);
    return status;
}

static uint32_t native_close_handle(uint64_t handle)
{
    if (is_registry_handle(handle)) return close_native_registry_key(handle & GUEST_REGISTRY_ID_MASK);
    if ((handle & ~GUEST_SECTION_MASK)==GUEST_SECTION_TAG) return close_guest_section(handle);
    if ((handle & ~GUEST_TOKEN_MASK)==GUEST_TOKEN_TAG) return close_guest_query_token(handle);
    if (handle>UINT32_MAX) return 0xc0000008;
    if (guest_file_or_console(handle)) return file_close(handle) ? 0xc0000008 : 0;
    return process_call(RPC_NATIVE_OBJECT_CLOSE,handle,0,0,0,0);
}

__attribute__((import_module("browser"),import_name("nativeIoCompletion")))
unsigned native_io_completion(unsigned op,unsigned handle,unsigned second,unsigned flags,
    uint64_t key,uint64_t value,uint64_t info,int64_t timeout,void *entries,unsigned count,unsigned *result);

static uint32_t create_native_io_object(unsigned operation,uintptr_t output,unsigned access,
                                        uintptr_t attributes,unsigned threads)
{
    if (!guest_can_access(output,8,WRITE)) return 0xc0000005;
    unsigned flags=0;
    if (attributes) {
        struct { uint32_t length,pad; uint64_t root,name; uint32_t flags,padding; uint64_t security,qos; } a;
        if (!guest_can_access(attributes,sizeof(a),READ)) return 0xc0000005;
        guest_read(&a,attributes,sizeof(a));
        if (a.length!=sizeof(a)) return 0xc000000d;
        if (a.root || a.name || a.security || a.qos || (a.flags&~2u)) return 0xc00000bb;
        flags=a.flags;
    }
    unsigned value=0;
    unsigned status=native_io_completion(operation,access,threads,flags,0,0,0,0,NULL,0,&value);
    uint64_t handle=status ? 0 : value;
    guest_write(output,&handle,8);
    return status;
}

static uint32_t post_native_io_completion(uint64_t handle,uint64_t reserve,unsigned require_reserve,
                                          uint64_t key,uint64_t value,unsigned status,uint64_t info)
{
    if (handle>UINT32_MAX || reserve>UINT32_MAX || (require_reserve && !reserve)) return 0xc0000008;
    unsigned unused;
    return native_io_completion(2,handle,reserve,status,key,value,info,0,NULL,0,&unused);
}

static uint32_t remove_native_io_completion(uint64_t handle,uintptr_t output,unsigned count,
                                            uintptr_t written,uintptr_t timeout,unsigned alertable)
{
    struct { uint64_t key,value; uint32_t status,pad; uint64_t info; } entries[64];
    if (handle>UINT32_MAX) return 0xc0000008;
    if (!count) return 0xc000000d;
    if (!guest_can_access(output,(uint64_t)count*sizeof(entries[0]),WRITE) ||
        !guest_can_access(written,4,WRITE)) return 0xc0000005;
    int64_t deadline=INT64_MAX;
    if (timeout) {
        if (!guest_can_access(timeout,8,READ)) return 0xc0000005;
        guest_read(&deadline,timeout,8);
    }
    /* Only the first request may block or deliver an APC. Continue polling
     * full transport batches without changing the caller's timeout. */
    unsigned removed=0;
    uint32_t status;
    do {
        unsigned batch=count-removed,received=0;
        if (batch>sizeof(entries)/sizeof(*entries)) batch=sizeof(entries)/sizeof(*entries);
        status=native_io_completion(3,handle,0,removed ? 0 : alertable,0,0,0,removed ? 0 : deadline,
                                    entries,batch,&received);
        if (status || !received || received>batch) break;
        guest_write(output+removed*sizeof(*entries),entries,received*sizeof(*entries));
        removed+=received;
        if (received<batch) break;
    } while (removed<count);
    guest_write(written,&removed,4);
    return removed ? 0 : dispatch_wait_apcs(status);
}

static uint32_t associate_native_wait_packet(uint64_t handle,uint64_t port,uint64_t target,
    uint64_t key,uint64_t value,unsigned status,uint64_t information,uintptr_t signaled)
{
    if (handle>UINT32_MAX || port>UINT32_MAX || target>UINT32_MAX) return 0xc0000008;
    if (signaled && !guest_can_access(signaled,1,WRITE)) return 0xc0000005;
    unsigned result=0;
    uint32_t code=native_io_completion(6,handle,target,port,key,value,information,status,NULL,0,&result);
    if (!code && signaled) {
        uint8_t value=!!result;
        guest_write(signaled,&value,1);
    }
    return code;
}

__attribute__((import_module("browser"),import_name("nativeAlpcPort")))
unsigned native_alpc_port(unsigned op,unsigned handle,unsigned flags,unsigned attrs,
                          uint64_t name,unsigned chars,uint64_t maximum,unsigned *result);

static uint32_t create_native_alpc_port(uintptr_t output,uintptr_t attributes,uintptr_t settings)
{
    if (!guest_can_access(output,8,WRITE)) return 0xc0000005;
    struct native_unicode_arg name={0};
    unsigned attrs=0,flags=0;
    uint64_t maximum=65535;
    if (attributes) {
        struct { uint32_t length,pad; uint64_t root,name; uint32_t flags,padding; uint64_t security,qos; } a;
        if (!guest_can_access(attributes,sizeof(a),READ)) return 0xc0000005;
        guest_read(&a,attributes,sizeof(a));
        if (a.length!=sizeof(a)) return 0xc000000d;
        if (a.root || a.security || a.qos || (a.flags&~0x42u)) return 0xc00000bb;
        if (a.name && !read_native_unicode(a.name,&name)) return 0xc0000005;
        attrs=a.flags;
    }
    if (settings) {
        struct { uint32_t flags,qos[3]; uint64_t maximum; } guest;
        if (!guest_can_access(settings,72,READ)) return 0xc0000005;
        guest_read(&guest,settings,sizeof(guest));
        flags=guest.flags;
        maximum=guest.maximum;
    }
    unsigned result=0;
    uint32_t status=native_alpc_port(0,0,flags,attrs,name.address,name.length/2,maximum,&result);
    const uint64_t handle=status ? 0 : result;
    guest_write(output,&handle,8);
    return status;
}

static uint32_t query_native_alpc_port(uint64_t handle,unsigned kind,uintptr_t output,unsigned capacity,uintptr_t used)
{
    struct { uint32_t flags,sequence; uint64_t context; } value={0};
    if (handle>UINT32_MAX) return 0xc0000008;
    if (kind) return 0xc0000003;
    if (capacity<sizeof(value)) return 0xc0000004;
    if (!guest_can_access(output,sizeof(value),WRITE) || (used && !guest_can_access(used,4,WRITE)))
        return 0xc0000005;
    uint32_t result[4]={0};
    uint32_t status=native_alpc_port(2,handle,0,0,0,0,0,result);
    if (!status) {
        value.flags=result[0];
        value.sequence=result[1];
        value.context=(uint64_t)result[3]<<32|result[2];
        const uint32_t length=sizeof(value);
        guest_write(output,&value,sizeof(value));
        if (used) guest_write(used,&length,4);
    }
    return status;
}

enum { ALPC_HEADER_SIZE=40, ALPC_MESSAGE_MAX=65535 };
__attribute__((import_module("browser"),import_name("nativeAlpcExchange")))
unsigned native_alpc_exchange(unsigned operation,unsigned handle,unsigned flags,unsigned attrs,uint64_t name,
    unsigned chars,uint64_t context,uint64_t maximum,int64_t deadline,void *bytes,unsigned length,unsigned capacity,unsigned *result);

static uint32_t get_alpc_length(uintptr_t pointer,uint32_t *length)
{
    uint64_t value=0;
    if (pointer) {
        if (!guest_can_access(pointer,8,READ|WRITE)) return 0xc0000005;
        guest_read(&value,pointer,8);
    }
    *length=value>ALPC_MESSAGE_MAX ? ALPC_MESSAGE_MAX : value;
    return 0;
}

static uint32_t copy_alpc_message(uintptr_t message,void *data,unsigned capacity,unsigned *bytes)
{
    uint16_t header[4];
    if (!guest_can_access(message,sizeof(header),READ)) return 0xc0000005;
    guest_read(header,message,sizeof(header));
    if (header[1]<ALPC_HEADER_SIZE || header[1]>capacity || header[0]!=header[1]-ALPC_HEADER_SIZE || header[3])
        return 0xc000000d;
    if (!guest_can_access(message,header[1],READ)) return 0xc0000005;
    guest_read(data,message,header[1]);
    *bytes=header[1];
    return 0;
}

static uint32_t validate_alpc_attributes(uintptr_t attrs,unsigned *flags)
{
    if (!attrs) { *flags=0; return 0; }
    struct { uint32_t length,pad; uint64_t root,name; uint32_t flags,padding; uint64_t security,qos; } a;
    if (!guest_can_access(attrs,sizeof(a),READ)) return 0xc0000005;
    guest_read(&a,attrs,sizeof(a));
    if (a.length!=sizeof(a)) return 0xc000000d;
    if (a.root || a.name || a.security || a.qos || (a.flags&~0x42u)) return 0xc00000bb;
    *flags=a.flags;
    return 0;
}

static uint32_t read_alpc_peer_settings(uintptr_t settings,uint64_t *maximum,unsigned *identify)
{
    if (!settings) return 0;
    struct { uint32_t flags,qos_length,level; uint8_t tracking,effective,padding[2]; uint64_t maximum; } peer;
    if (!guest_can_access(settings,72,READ)) return 0xc0000005;
    guest_read(&peer,settings,sizeof(peer));
    if (peer.flags&~0x70000u) return 0xc00000bb;
    if ((peer.qos_length && peer.qos_length!=12) || peer.level>3 || peer.tracking>1 || peer.effective>1)
        return 0xc000000d;
    if (peer.maximum) *maximum=peer.maximum;
    if (identify) *identify=(peer.flags&0x10000) && peer.level>=1;
    return 0;
}

struct alpc_context {
    uint64_t port,message;
    uint32_t sequence,id,callback,pad;
};

static uintptr_t alpc_context_address(uintptr_t attrs,unsigned mask)
{
    /* AMD64 ALPC_SECURITY_ATTR and ALPC_VIEW_ATTR precede ALPC_CONTEXT_ATTR. */
    return attrs+8+((mask&0x80000000u) ? 24 : 0)+((mask&0x40000000u) ? 32 : 0);
}

static uint32_t validate_alpc_message_attributes(uintptr_t send,uintptr_t receive)
{
    if (receive) {
        uint32_t mask;
        if (!guest_can_access(receive,8,READ|WRITE)) return 0xc0000005;
        guest_read(&mask,receive,4);
        if ((mask&0x20000000u) && !guest_can_access(alpc_context_address(receive,mask),
                                                    sizeof(struct alpc_context),WRITE)) return 0xc0000005;
    }
    if (send) {
        if (!guest_can_access(send,8,READ)) return 0xc0000005;
        uint32_t masks[2];
        guest_read(masks,send,8);
        if (masks[1]&~masks[0]) return 0xc000000d;
        if (masks[1]&~0xa2000000u) return 0xc00000bb;
        if ((masks[1]&0x20000000u) && !guest_can_access(alpc_context_address(send,masks[0]),
                                                       sizeof(struct alpc_context),READ)) return 0xc0000005;
        if (masks[1]&0x80000000u) {
            /* Only the default security context is meaningful in a single-identity guest. */
            struct { uint32_t flags,pad; uint64_t qos,context; } security;
            if (!guest_can_access(send+8,sizeof(security),READ)) return 0xc0000005;
            guest_read(&security,send+8,sizeof(security));
            if (security.flags || security.qos || security.context!=UINT64_MAX-1) return 0xc00000bb;
        }
    }
    return 0;
}

static void clear_alpc_receive_attributes(uintptr_t attributes)
{
    const uint32_t valid=0;
    if (attributes) guest_write(attributes+4,&valid,4);
}

static uint32_t read_alpc_deadline(uintptr_t input,int64_t *deadline)
{
    *deadline=INT64_MAX;
    if (input) {
        if (!guest_can_access(input,8,READ)) return 0xc0000005;
        guest_read(deadline,input,8);
    }
    return 0;
}

static uint32_t connect_native_alpc_port(uintptr_t output,uintptr_t name_ptr,uintptr_t attributes,uintptr_t settings,
    unsigned flags,uintptr_t server_identity,uintptr_t message,uintptr_t length,uintptr_t send_attrs,
    uintptr_t receive_attrs,uintptr_t timeout,int extended)
{
    if (!guest_can_access(output,8,WRITE)) return 0xc0000005;
    if ((!extended && server_identity) || (flags&~0x20000u)) return 0xc00000bb;
    unsigned lookup=0;
    if (extended) {
        struct { uint32_t length,pad; uint64_t root,name; uint32_t flags,padding; uint64_t security,qos; } port;
        if (!guest_can_access(name_ptr,sizeof(port),READ)) return 0xc0000005;
        guest_read(&port,name_ptr,sizeof(port));
        if (port.length!=sizeof(port) || !port.name) return 0xc000000d;
        if (port.root || port.security || port.qos || (port.flags&~0x40u)) return 0xc00000bb;
        if (server_identity && !guest_can_access(server_identity,20,READ)) return 0xc0000005;
        lookup=port.flags;
        name_ptr=port.name;
    }
    if (!!message!=!!length) return 0xc000000d;
    struct native_unicode_arg name;
    if (!read_native_unicode(name_ptr,&name)) return 0xc0000005;
    uint32_t attrs,capacity,status;
    int64_t deadline;
    uint64_t maximum=ALPC_MESSAGE_MAX;
    unsigned identify=0;
    if ((status=read_alpc_peer_settings(settings,&maximum,&identify)) ||
        (status=validate_alpc_attributes(attributes,&attrs)) ||
        (status=validate_alpc_message_attributes(send_attrs,receive_attrs)) ||
        (status=get_alpc_length(length,&capacity)) ||
        (status=read_alpc_deadline(timeout,&deadline))) return status;
    unsigned char bytes[ALPC_MESSAGE_MAX]={0,0,ALPC_HEADER_SIZE};
    unsigned size=ALPC_HEADER_SIZE,result[2]={0};
    if (message) {
        if (capacity<ALPC_HEADER_SIZE) return 0xc0000023;
        if (!guest_can_access(message,capacity,WRITE)) return 0xc0000005;
        if ((status=copy_alpc_message(message,bytes,capacity,&size))) return status;
    }
    if (extended) attrs=(attrs&2)|lookup;
    status=native_alpc_exchange(0,0,flags,attrs,name.address,name.length/2,identify|(server_identity ? 2 : 0),
                                maximum,deadline,bytes,size,capacity,result);
    const uint64_t handle=status ? 0 : result[0];
    guest_write(output,&handle,8);
    if (!status && message) {
        const uint64_t size=result[1];
        guest_write(message,bytes,size);
        guest_write(length,&size,8);
    }
    if (!status) clear_alpc_receive_attributes(receive_attrs);
    return status;
}

static uint32_t accept_native_alpc_port(uintptr_t output,uint64_t listener,unsigned flags,uintptr_t attributes,
    uintptr_t settings,uint64_t context,uintptr_t message,uintptr_t message_attrs,unsigned accept)
{
    if (listener>UINT32_MAX) return 0xc0000008;
    if (!guest_can_access(output,8,WRITE)) return 0xc0000005;
    if (flags) return 0xc00000bb;
    unsigned char bytes[ALPC_HEADER_SIZE];
    unsigned attrs,status,result[2]={0};
    uint64_t maximum=ALPC_MESSAGE_MAX;
    if ((status=read_alpc_peer_settings(settings,&maximum,NULL)) ||
        (status=validate_alpc_attributes(attributes,&attrs)) ||
        (status=validate_alpc_message_attributes(message_attrs,0))) return status;
    if (!guest_can_access(message,sizeof(bytes),READ)) return 0xc0000005;
    guest_read(bytes,message,sizeof(bytes));
    status=native_alpc_exchange(1,listener,accept,attrs,0,0,context,maximum,0,bytes,sizeof(bytes),0,result);
    const uint64_t handle=status ? 0 : result[0];
    guest_write(output,&handle,8);
    return status;
}

static uint32_t send_receive_native_alpc_port(uint64_t handle,unsigned flags,uintptr_t send,uintptr_t send_attrs,
    uintptr_t receive,uintptr_t length,uintptr_t receive_attrs,uintptr_t timeout)
{
    if (handle>UINT32_MAX) return 0xc0000008;
    /* The broker queues the request before waiting for the peer's reply. */
    if (flags&~0x30000u) return 0xc00000bb;
    if ((flags&0x20000u) && (!send || !receive || (flags&0x10000u))) return 0xc000000d;
    if ((!send && (!receive || flags)) || (!!receive!=!!length)) return 0xc000000d;
    unsigned char bytes[ALPC_MESSAGE_MAX];
    unsigned capacity,size=0,result[4]={0},status;
    int64_t deadline;
    if ((status=validate_alpc_message_attributes(send_attrs,receive_attrs)) ||
        (status=get_alpc_length(length,&capacity)) ||
        (status=read_alpc_deadline(timeout,&deadline))) return status;
    if (receive && capacity && !guest_can_access(receive,capacity,WRITE)) return 0xc0000005;
    if (send && (status=copy_alpc_message(send,bytes,sizeof(bytes),&size))) return status;
    status=native_alpc_exchange(2,handle,flags,!!receive,0,0,0,0,deadline,bytes,size,capacity,result);
    if (receive && (!status || status==0xc0000023)) {
        const uint64_t received=result[1];
        guest_write(length,&received,8);
        if (!status && received) guest_write(receive,bytes,received);
        if (!status && receive_attrs) {
            uint32_t mask;
            guest_read(&mask,receive_attrs,4);
            const uint32_t valid=mask&0x20000000u;
            if (valid) {
                struct alpc_context context={.port=result[2]|((uint64_t)result[3]<<32),.sequence=result[0]};
                guest_read(&context.id,receive+24,4);
                guest_write(alpc_context_address(receive_attrs,mask),&context,sizeof(context));
            }
            guest_write(receive_attrs+4,&valid,4);
        }
    }
    return status;
}
__attribute__((import_module("browser"),import_name("registryOpen")))
extern unsigned registry_open(unsigned key,uint64_t path,unsigned options,unsigned access,uint64_t result,
                              unsigned create,uint64_t disposition);
__attribute__((import_module("browser"),import_name("registryQuery")))
extern unsigned registry_query(unsigned key,uint64_t name,uint64_t path,uint64_t type,uint64_t bytes,uint64_t size);
__attribute__((import_module("browser"),import_name("registryClose")))
extern unsigned registry_close(unsigned key);
__attribute__((import_module("browser"),import_name("registryExtended")))
extern unsigned registry_extended(unsigned op,unsigned key,unsigned index,unsigned info_class,
                                  uint64_t out,unsigned size,uint64_t returned);
__attribute__((import_module("browser"),import_name("registryWrite")))
extern unsigned registry_write(unsigned key,uint64_t name,unsigned reserved,unsigned type,uint64_t bytes,unsigned size);
static unsigned query_registry_data(unsigned op,uint64_t key,unsigned index,unsigned info_class,
                                    uint64_t out,unsigned size,uint64_t returned)
{
    if ((returned && !guest_can_access(returned,4,WRITE)) ||
        (size && !guest_can_access(out,size,WRITE))) return 0xc0000005; /* STATUS_ACCESS_VIOLATION */
    if (is_registry_handle(key)) key &= GUEST_REGISTRY_ID_MASK;
    if (key>UINT32_MAX) return 0xc0000008; /* STATUS_INVALID_HANDLE */
    return registry_extended(op,key,index,info_class,out,size,returned);
}
WINE_IMPORT("LdrResolveDelayLoadedAPI")
extern uintptr_t resolve_delay(uintptr_t base, uintptr_t desc, uintptr_t dllhook,
                               uintptr_t syshook, uintptr_t addr, unsigned flags);
WINE_IMPORT("GetEnvironmentVariableW") unsigned get_environment_variable_w(uintptr_t,uintptr_t,unsigned);
WINE_IMPORT("SetEnvironmentStringsW") int set_environment_strings_w(uintptr_t);
WINE_IMPORT("SetEnvironmentVariableW") int set_environment_variable_w(uintptr_t,uintptr_t);
WINE_IMPORT("ExpandEnvironmentStringsW") unsigned expand_environment_strings_w(uintptr_t,uintptr_t,unsigned);
WINE_IMPORT("GetEnvironmentStringsW") uintptr_t get_environment_strings_w(void);
EXPORT("allocateInitialValue") uintptr_t allocate_initial_value(unsigned chars) {
    return chars && chars<=32767 ? heap_alloc(process_heap_handle(),0,chars*sizeof(uint16_t)) : 0;
}
EXPORT("setInitialVariable") int set_initial_variable(unsigned offset, uintptr_t value) {
    if (!offset || offset>=PAGE/2) return 0;
    uintptr_t start=EXECUTE_STARTUP_BASE+CWD_OFFSET;
    int result=set_environment_variable_w(start,value ? value : start+offset*2);
    if (value) heap_free(process_heap_handle(),0,value);
    return result;
}
WINE_IMPORT("FreeEnvironmentStringsW") int free_environment_strings_w(uintptr_t);
WINE_IMPORT("mapped_load_library_a") extern uintptr_t load_library_a(uintptr_t name);
WINE_IMPORT("mapped_load_library_w") extern uintptr_t load_library_w(uintptr_t name);
WINE_IMPORT("mapped_get_proc_address") extern uintptr_t get_proc_address(uintptr_t module, uintptr_t name);
WINE_IMPORT("mapped_tls_alloc") extern unsigned mapped_tls_alloc(void);
WINE_IMPORT("mapped_tls_free") extern unsigned mapped_tls_free(unsigned index);
WINE_IMPORT("mapped_tls_get") extern uintptr_t mapped_tls_get(unsigned index);
WINE_IMPORT("mapped_tls_set") extern unsigned mapped_tls_set(unsigned index,uintptr_t value);
WINE_IMPORT("mapped_module_handle_a") extern uintptr_t mapped_module_handle_a(uintptr_t name);
WINE_IMPORT("mapped_module_handle_w") extern uintptr_t mapped_module_handle_w(uintptr_t name);
WINE_IMPORT("mapped_module_filename") extern unsigned mapped_module_filename(uintptr_t module, uintptr_t buffer, unsigned chars);
WINE_IMPORT("mapped_find_module") extern uintptr_t find_module(uintptr_t name, unsigned chars);
WINE_IMPORT("RtlFlsAlloc") extern unsigned fls_alloc(uintptr_t callback, uintptr_t out);
WINE_IMPORT("RtlFlsFree") extern unsigned fls_free(unsigned index);
WINE_IMPORT("RtlFlsGetValue") extern unsigned fls_get(unsigned index, uintptr_t out);
WINE_IMPORT("RtlFlsSetValue") extern unsigned fls_set(unsigned index, uintptr_t value);
WINE_IMPORT("RtlProcessFlsData") extern void fls_process(uintptr_t data, unsigned flags);
WINE_IMPORT("mapped_load_counted") extern unsigned ldr_load(uintptr_t name, unsigned chars, uintptr_t output, int search);
WINE_IMPORT("mapped_query_image") extern unsigned query_mapped_image(uintptr_t address, uintptr_t output);
static unsigned query_guest_virtual_memory(uint64_t process,uintptr_t address,unsigned kind,
                                          uintptr_t output,size_t size,uintptr_t returned)
{
    if (!process) return 0xc0000008;
    if (process!=UINT64_MAX) {
        if (process>UINT32_MAX) return 0xc0000008;
        unsigned values[4]={0};
        unsigned status=process_request(RPC_PROCESS_VM_QUERY_ID,process,0,NULL,NULL,values);
        if (status) return status;
        if (values[0]!=current_pid()) return 0xc00000bb;
    }
    /* AMD64 MemoryBasicInformation, MemoryWorkingSetExInformation and
     * MemoryImageInformation use different return lengths. */
    if (kind!=0 && kind!=4 && kind!=6) return 0xc0000003;
    const uint64_t length=kind==0 ? 48 : kind==6 ? 24 : size;
    if (size<length) return 0xc0000004;
    if (returned && !guest_can_access(returned,8,WRITE)) return 0xc0000005;
    unsigned status;
    if (!kind) status=query_virtual_memory_basic(address,output,size);
    else if (kind==4) status=query_guest_working_set(output,size);
    else if (!guest_can_access(output,length,WRITE)) return 0xc0000005;
    else status=query_mapped_image(address,output);
    if (!status && returned) guest_write(returned,&length,sizeof(length));
    return status;
}
WINE_IMPORT("mapped_find_procedure") extern unsigned find_procedure(uintptr_t module, uintptr_t name, unsigned length, unsigned ordinal, uintptr_t address);
WINE_IMPORT("RtlFindActivationContextSectionString") extern unsigned actctx_find_string(unsigned,uintptr_t,unsigned,uintptr_t,uintptr_t);
WINE_IMPORT("RtlFindActivationContextSectionGuid") extern unsigned actctx_find_guid(unsigned,uintptr_t,unsigned,uintptr_t,uintptr_t);
WINE_IMPORT("RtlQueryInformationActivationContext") extern unsigned actctx_query(unsigned,uintptr_t,uintptr_t,unsigned,uintptr_t,uintptr_t,uintptr_t);
WINE_IMPORT("RtlQueryInformationActiveActivationContext") extern unsigned actctx_query_active(unsigned,uintptr_t,uintptr_t,uintptr_t);
WINE_IMPORT("RtlQueryActivationContextApplicationSettings") extern unsigned actctx_query_settings(unsigned,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
WINE_IMPORT("RtlCreateActivationContext") extern unsigned actctx_create(uintptr_t,uintptr_t);
WINE_IMPORT("RtlGetActiveActivationContext") extern unsigned actctx_get_active(uintptr_t);
WINE_IMPORT("RtlActivateActivationContext") extern unsigned actctx_activate(unsigned,uintptr_t,uintptr_t);
WINE_IMPORT("RtlDeactivateActivationContext") extern void actctx_deactivate(unsigned,uintptr_t);
WINE_IMPORT("RtlReleaseActivationContext") extern void actctx_release(uintptr_t);
WINE_IMPORT("RtlImageNtHeader")
extern uintptr_t rtl_image_header(uintptr_t);
WINE_IMPORT("RtlImageDirectoryEntryToData")
extern uintptr_t rtl_image_directory(uintptr_t, unsigned, unsigned, uintptr_t);
WINE_IMPORT("RtlImageRvaToSection")
extern uintptr_t rtl_image_section(uintptr_t, uintptr_t, unsigned);
WINE_IMPORT("RtlImageRvaToVa")
extern uintptr_t rtl_image_rva(uintptr_t, uintptr_t, unsigned, uintptr_t);
WINE_IMPORT("RtlFindExportedRoutineByName")
extern uintptr_t rtl_find_direct_export(uintptr_t, uintptr_t);
WINE_IMPORT("RtlMultiByteToUnicodeN")
extern unsigned rtl_mb_to_wide(uintptr_t, unsigned, uintptr_t, uintptr_t, unsigned);
WINE_IMPORT("RtlMultiByteToUnicodeSize")
extern unsigned rtl_mb_to_wide_size(uintptr_t, uintptr_t, unsigned);
WINE_IMPORT("RtlUnicodeToMultiByteN")
extern unsigned rtl_wide_to_mb(uintptr_t, unsigned, uintptr_t, uintptr_t, unsigned);
WINE_IMPORT("RtlUnicodeToMultiByteSize")
extern unsigned rtl_wide_to_mb_size(uintptr_t, uintptr_t, unsigned);
WINE_IMPORT("RtlInitAnsiString")
extern void rtl_init_ansi(uintptr_t, uintptr_t);
WINE_IMPORT("RtlInitAnsiStringEx")
extern unsigned rtl_init_ansi_ex(uintptr_t, uintptr_t);
WINE_IMPORT("RtlInitUnicodeString")
extern void rtl_init_unicode(uintptr_t, uintptr_t);
WINE_IMPORT("RtlInitUnicodeStringEx")
extern unsigned rtl_init_unicode_ex(uintptr_t, uintptr_t);
WINE_IMPORT("RtlFreeAnsiString")
extern void rtl_free_ansi(uintptr_t);
WINE_IMPORT("RtlFreeUnicodeString")
extern void rtl_free_unicode(uintptr_t);
WINE_IMPORT("RtlAnsiStringToUnicodeString")
extern unsigned rtl_ansi_to_unicode(uintptr_t, uintptr_t, unsigned);
WINE_IMPORT("RtlUnicodeStringToAnsiString")
extern unsigned rtl_unicode_to_ansi(uintptr_t, uintptr_t, unsigned);
WINE_IMPORT("RtlCreateUnicodeString")
extern unsigned rtl_create_unicode(uintptr_t, uintptr_t);
WINE_IMPORT("RtlCreateUnicodeStringFromAsciiz")
extern unsigned rtl_create_unicode_ascii(uintptr_t, uintptr_t);
#define RTL_GATE_VOID(name, types, args) WINE_IMPORT(#name) extern void rtl_guest_##name types;
#define RTL_GATE_RETURN(type, name, types, args) WINE_IMPORT(#name) extern type rtl_guest_##name types;
#include "../wine/ntdll/rtl-gates.inc"
#undef RTL_GATE_VOID
#undef RTL_GATE_RETURN
WINE_IMPORT("RtlSetHeapInformation") extern unsigned set_guest_heap_information(uintptr_t,unsigned,uintptr_t,size_t);
WINE_IMPORT("execute_walk_unwind")
extern uint32_t execute_walk_unwind(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
WINE_IMPORT("execute_seh_unwind_static_v1")
extern uint32_t execute_seh_unwind_static_v1(uintptr_t,uintptr_t,uintptr_t,uintptr_t);

/* Private worker inspection only, no PE service gate. Input is a disposable
 * AMD64 CONTEXT, not the live register block. Use authoritative thread stack
 * bounds, never guest-writable NT_TIB fields. */
EXPORT("executeStaticUnwindStepV1")
uint32_t execute_static_unwind_step(uintptr_t context, uintptr_t result)
{
    enum { context_size=0x4d0 };
    const size_t result_size=sizeof(struct execute_static_unwind_result_v1);
    uint32_t status=0xc000000d;
    struct guest_thread *thread=active;
    if (!thread || !thread->teb || thread->stack_limit>=thread->stack_top ||
        (context&15) || (result&7) || context>=VA_LIMIT || result>=VA_LIMIT ||
        (context<=result ? result-context<context_size : context-result<result_size))
        return status;
    begin_mapping();
    if (!guest_can_access(context,context_size,READ|WRITE) ||
        !guest_can_access(result,result_size,READ|WRITE))
        status=0xc0000005;
    else status=execute_seh_unwind_static_v1(context,result,thread->stack_limit,thread->stack_top);
    end_mapping();
    return status;
}

WINE_IMPORT("execute_seh_search_static_v1")
extern uint32_t execute_seh_search_static_v1(uintptr_t,uintptr_t,uintptr_t,uintptr_t,
                                             uintptr_t,uintptr_t,uintptr_t);

/* Private: the initial process entry is the only proven terminal stack root
 * for now. The DLL attach path and additional worker roots are deliberately
 * not inferred. Calling this inspection never raises or dispatches anything. */
EXPORT("executeStaticUnwindSearchV1")
uint32_t execute_static_unwind_search(uintptr_t context,uintptr_t result)
{
    enum { context_size=0x4d0 };
    const size_t result_size=sizeof(struct execute_static_search_result_v1);
    struct guest_thread *thread=active;
    if (!thread || !thread->seh_root_entry) return 0xc00000bb;
    if ((context&15) || (result&7) || context>=VA_LIMIT || result>=VA_LIMIT ||
        (context<=result ? result-context<context_size : context-result<result_size))
        return 0xc000000d;
    uint32_t status=0xc0000005;
    begin_mapping();
    if (guest_can_access(context,context_size,READ) && guest_can_access(result,result_size,WRITE))
        status=execute_seh_search_static_v1(context,result,thread->stack_limit,thread->stack_top,
                                             thread->seh_root_entry,thread->stack_top-40,gates);
    end_mapping();
    return status;
}

WINE_IMPORT("guest_vsnprintf")
extern int guest_vsnprintf(uintptr_t, size_t, uintptr_t, uintptr_t);
WINE_IMPORT("guest_vsnwprintf")
extern int guest_vsnwprintf(uintptr_t, size_t, uintptr_t, uintptr_t);
uint64_t execute_exchange_guest_software_filter(uint64_t);
uint32_t execute_guest_software_terminal(uintptr_t,uintptr_t,unsigned);
int32_t execute_direct_unhandled_filter(uintptr_t);

/* GUI thunks below the current stack pointer do not retire a guest
 * instruction. If their temporary packet straddles the guard page, take
 * the same stack-growth path as a callback push. The caller still checks
 * access, including on alternate stacks and at the reservation boundary. */
static uint64_t gui_stack_packet(size_t size)
{
    const uint64_t sp=regs.gpr[4], scratch=(sp-size)&~UINT64_C(15);
    if (sp<=active->stack_top && sp>=active->stack_limit &&
        scratch>=active->stack_bottom && scratch<active->stack_limit &&
        grow_guest_stack(active->teb,active->stack_bottom,&active->stack_limit,scratch)) return 0;
    return scratch;
}

/* The broker owns both window fields. Only a procedure replacement needs
 * executable memory. User data is a pointer-sized value, never a guest PC. */
static uint64_t window_procedure_long(uint64_t hwnd,uint64_t candidate,unsigned op,int for_send)
{
    if (!hwnd || hwnd>UINT32_MAX) {
        set_last_error(1400); /* ERROR_INVALID_WINDOW_HANDLE */
        return 0;
    }
    if (!op) candidate=0;
    const uint64_t scratch=gui_stack_packet(8);
    uint64_t old=0;
    unsigned status=0;
    begin_mapping();
    if (!guest_can_access(scratch,sizeof(candidate),READ|WRITE)) status=0xc0000005;
    else if (op!=WINDOW_PROCEDURE_GET && (!candidate || candidate>=VA_LIMIT ||
             !guest_can_access(candidate,1,EXEC))) status=0xc000000d;
    else {
        guest_write(scratch,&candidate,sizeof(candidate));
        status=gui_request(hwnd,GUI_WINDOW_PROCEDURE,op,scratch);
        if (!status) {
            guest_read(&old,scratch,sizeof(old));
            if (for_send && (!old || old>=VA_LIMIT || !guest_can_access(old,1,EXEC)))
                status=0xc0000005;
        }
    }
    end_mapping();
    if (status==0xc0000008) set_last_error(1400);
    else if (status) wine_set_error_status(status);
    return status ? 0 : old;
}

/* Transfer only validated scalar metadata to the owner broker. The guest
 * WndProc receives the original notification pointer after this lease ends. */
static unsigned prepare_updown_fixture_send(uint64_t hwnd,uint32_t msg,uint64_t in)
{
    struct {uint64_t wp,lp,proc;} args;
    struct {uint64_t source,id,proc;} packet={0};
    unsigned status=0xc000000d, action=UPDOWN_FIXTURE_SEND_SCALAR;
    const uint64_t scratch=gui_stack_packet(sizeof(packet));
    begin_mapping();
    if (!hwnd || hwnd>UINT32_MAX) { status=0xc0000008; goto done; }
    if (!guest_can_access(in,sizeof(args),READ|WRITE) ||
        !guest_can_access(scratch,sizeof(packet),READ|WRITE)) { status=0xc0000005; goto done; }
    guest_read(&args,in,sizeof(args));
    if (msg>=0x0465 && msg<=0x0468) {
        if (args.wp) goto done;
        if (msg==0x0466 || msg==0x0468) { if (args.lp) goto done; }
        else if (args.lp!=(uint32_t)args.lp && args.lp!=(uint64_t)(int64_t)(int32_t)args.lp) goto done;
        packet.source=hwnd;
    } else if (msg==0x004e) { /* WM_NOTIFY / AMD64 NMUPDOWN */
        struct {uint64_t child,id; uint32_t code,reserved; int32_t pos,delta;} header;
        if (!args.lp || !guest_can_access(args.lp,sizeof(header),READ|WRITE)) {
            status=0xc0000005;
            goto done;
        }
        guest_read(&header,args.lp,sizeof(header));
        if (header.code!=(uint32_t)-722 || args.wp!=header.id) goto done; /* UDN_DELTAPOS */
        action=UPDOWN_FIXTURE_SEND_NOTIFY;
        packet.source=header.child;
        packet.id=header.id;
    } else if (msg==0x0114) { /* WM_HSCROLL, SB_THUMBPOSITION only */
        if (args.wp>UINT32_MAX || (args.wp&0xffff)!=4) goto done;
        action=UPDOWN_FIXTURE_SEND_HSCROLL;
        packet.source=args.lp;
    } else { status=0xc00000bb; goto done; }
    if (!packet.source || packet.source>UINT32_MAX) { status=0xc0000008; goto done; }
    guest_write(scratch,&packet,sizeof(packet));
    status=gui_request(hwnd,GUI_UPDOWN_FIXTURE_SEND,action,scratch);
    if (status) goto done;
    guest_read(&packet,scratch,sizeof(packet));
    if (!packet.proc || packet.proc>=VA_LIMIT || !guest_can_access(packet.proc,1,EXEC)) {
        status=0xc0000005;
        goto done;
    }
    guest_write(in+offsetof(typeof(args),proc),&packet.proc,sizeof(packet.proc));
done:
    end_mapping();
    if (status==0xc0000008) set_last_error(1400);
    else if (status) wine_set_error_status(status);
    return !status;
}

/* The compact PE and Wine Win32u entry points share the same USER state.
 * All callbacks execute in the owning emulated thread, not the host worker. */
static uint64_t window_style_long(uint32_t hwnd,int32_t index,uint64_t value,int write) {
    if (index==-21) { /* GWLP_USERDATA is an opaque scalar. No guest mapping lease is needed. */
        uint64_t old=0;
        unsigned status=hwnd ? window_user_data(hwnd,!!write,write ? value : 0,&old) : 0xc0000008;
        if (status==0xc0000008) set_last_error(1400);
        else if (status) wine_set_error_status(status);
        return status ? 0 : old;
    }
    const int32_t exstyle=-20, style=-16, id=-12, parent=-8;
    if (index!=exstyle && index!=style && (write || (index!=id && index!=parent))) {
        set_last_error(1413); /* ERROR_INVALID_INDEX outside this slice */
        return 0;
    }

    /* Win64 has no red zone. Reserve 16 aligned bytes below the caller's RSP;
     * the callback entry allocates its own frame strictly below this block. */
    uint64_t scratch=gui_stack_packet(16);
    uint32_t words[4];
    if (!guest_can_access(scratch,sizeof(words),WRITE|READ)) {
        set_last_error(998); /* ERROR_NOACCESS */
        return 0;
    }
    unsigned op=!write ? GUI_READ_WINDOW_STYLE :
        index==style ? GUI_PREPARE_WINDOW_STYLE : GUI_PREPARE_WINDOW_EXSTYLE;
    if (!gui_request(hwnd,op,(uint32_t)index,scratch)) {
        set_last_error(1400);
        return 0;
    }
    guest_read(words,scratch,sizeof(words));
    if (words[0]) {
        set_last_error(words[0]);
        return 0;
    }
    if (!write) return words[1] | ((uint64_t)words[2]<<32);

    uint64_t proc=(uint64_t)words[2] | ((uint64_t)words[3]<<32);
    uint32_t styles[2]={words[1],value};
    if (!proc) {
        set_last_error(1400);
        return 0;
    }
    guest_write(scratch,styles,sizeof(styles));
    enter_guest_callback(proc,hwnd,0x007c,(uint64_t)(int64_t)index,scratch); /* WM_STYLECHANGING */
    guest_read(styles,scratch,sizeof(styles));

    /* Callback may change styleNew or destroy/re-create the window. The server
     * revalidates both the generation and owner before committing styleNew. */
    op=index==style ? GUI_WRITE_WINDOW_STYLE : GUI_WRITE_WINDOW_EXSTYLE;
    if (!gui_request(hwnd,op,styles[1],scratch)) {
        set_last_error(1400);
        return 0;
    }
    guest_read(words,scratch,sizeof(words));
    if (words[0]) {
        set_last_error(words[0]);
        return 0;
    }
    styles[0]=words[1]; styles[1]=words[2];
    guest_write(scratch,styles,sizeof(styles));
    enter_guest_callback(proc,hwnd,0x007d,(uint64_t)(int64_t)index,scratch); /* WM_STYLECHANGED */
    return words[1];
}

static uint32_t input_window(unsigned query) {
    const uint64_t scratch=gui_stack_packet(16);
    uint32_t words[4];
    if (!guest_can_access(scratch,sizeof(words),WRITE|READ) ||
        !gui_request(0,GUI_QUERY_INPUT_WINDOW,query,scratch)) return 0;
    guest_read(words,scratch,sizeof(words));
    return words[0];
}

static uint64_t guest_focus_callback(uint32_t hwnd,unsigned stage,uint64_t scratch)
{
    uint32_t words[4];
    if (!gui_request(hwnd,GUI_CHANGE_FOCUS,stage,scratch)) return 0;
    guest_read(words,scratch,sizeof(words));
    return (uint64_t)words[0] | ((uint64_t)words[1]<<32);
}
/* NtUserSetFocus can be called directly from a Wine PE, bypassing the
 * USER32 SetActiveWindow wrapper. Revalidate the HWND after each callback. */
static void guest_focus_activation(uint32_t hwnd,int activating,int foreground,uint32_t other,uint64_t scratch)
{
    uint64_t proc=guest_focus_callback(hwnd,FOCUS_NOTIFY_PREVIOUS,scratch);
    if (proc) enter_guest_callback(proc,hwnd,0x0086,activating && foreground,other); /* WM_NCACTIVATE */
    proc=guest_focus_callback(hwnd,FOCUS_NOTIFY_PREVIOUS,scratch);
    if (proc) enter_guest_callback(proc,hwnd,0x0006,activating,other); /* WM_ACTIVATE */
}

static int activate_guest_focus_root(uint32_t top,uint64_t scratch)
{
    uint32_t state[4];
    if (!gui_request(top,GUI_SET_ACTIVE_WINDOW,UINT32_MAX,scratch)) return 0;
    guest_read(state,scratch,sizeof(state));
    const uint32_t previous=state[0];
    if (previous!=top) {
        if (previous) guest_focus_activation(previous,0,0,top,scratch);
        if (!gui_request(top,GUI_SET_ACTIVE_WINDOW,previous,scratch)) return 0;
        guest_read(state,scratch,sizeof(state));
        guest_focus_activation(top,1,state[2],previous,scratch);
    }
    return input_window(WINDOW_INPUT_ACTIVE)==top;
}

static uint32_t change_guest_focus(uint32_t hwnd)
{
    const uint64_t scratch=gui_stack_packet(16);
    uint32_t words[4];
    if (!guest_can_access(scratch,sizeof(words),WRITE|READ)) {
        set_last_error(998);
        return 0;
    }
    if (!gui_request(hwnd,GUI_CHANGE_FOCUS,FOCUS_COMMIT,scratch)) {
        set_last_error(1400);
        return 0;
    }
    guest_read(words,scratch,sizeof(words));
    if (words[3]) {
        if (!activate_guest_focus_root(words[3],scratch) ||
            !gui_request(hwnd,GUI_CHANGE_FOCUS,FOCUS_COMMIT,scratch)) return 0;
        guest_read(words,scratch,sizeof(words));
    }
    if (words[0]) {
        set_last_error(words[0]);
        return 0;
    }
    if (!words[2]) return 0;
    const uint32_t previous=words[1];
    if (previous==hwnd) return previous;

    uint64_t callback;
    if (previous && (callback=guest_focus_callback(previous,FOCUS_NOTIFY_PREVIOUS,scratch)))
        enter_guest_callback(callback,previous,0x0008,hwnd,0); /* WM_KILLFOCUS */
    /* The first callback can reenter SetFocus or destroy this HWND.
     * Look up its current generation, thread and focus before notifying. */
    if (hwnd && (callback=guest_focus_callback(hwnd,FOCUS_NOTIFY_CURRENT,scratch)))
        enter_guest_callback(callback,hwnd,0x0007,previous,0); /* WM_SETFOCUS */
    return previous;
}
static uint32_t window_query(uint32_t hwnd,unsigned op,uint64_t arg) {
    const int owner=op==GUI_QUERY_WINDOW_THREAD;
    if (!owner && op!=GUI_QUERY_WINDOW_RELATION) {
        set_last_error(87);
        return 0;
    }
    uint64_t scratch=gui_stack_packet(16);
    uint32_t words[4];
    if (!guest_can_access(scratch,sizeof(words),WRITE|READ)) {
        set_last_error(998); /* ERROR_NOACCESS */
        return 0;
    }
    if (!gui_request(hwnd,op,owner ? 0 : (uint32_t)arg,scratch)) {
        set_last_error(1400);
        return 0;
    }
    guest_read(words,scratch,sizeof(words));
    if (words[0]) {
        set_last_error(words[0]);
        return 0;
    }
    if (owner && arg) {
        if (!guest_can_access(arg,sizeof(words[2]),WRITE)) {
            set_last_error(998);
            return 0;
        }
        guest_write(arg,&words[2],sizeof(words[2]));
    }
    if (!owner && arg==WINDOW_QUERY_ENABLED) set_last_error(0);
    return words[1];
}

static int read_window_geometry(uint32_t hwnd,unsigned kind,uint32_t words[4])
{
    uint64_t scratch=gui_stack_packet(16);
    if (!guest_can_access(scratch,4*sizeof(*words),WRITE|READ)) {
        set_last_error(998); /* ERROR_NOACCESS */
        return 0;
    }
    if (!gui_request(hwnd,GUI_READ_WINDOW_GEOMETRY,kind,scratch)) {
        /* A live HWND with no registered surface geometry is not a fake
         * zero-sized window. It may be a not-yet-ported dialog child. */
        set_last_error(hwnd && gui_request(hwnd,GUI_IS_WINDOW,0,0) ? 120 : 1400);
        return 0;
    }
    guest_read(words,scratch,4*sizeof(*words));
    return 1;
}

struct window_map_params { uint64_t to,points; uint32_t count,dpi; };
_Static_assert(sizeof(struct window_map_params)==24,"Wine AMD64 MapWindowPoints parameters");

static int map_window_points(uint32_t from,uint32_t to,uint64_t points,uint32_t count,uint32_t offsets[2])
{
    uint32_t source[4]={0}, target[4]={0};
    if ((from && !read_window_geometry(from,WINDOW_GEOMETRY_CLIENT_ORIGIN,source)) ||
        (to && !read_window_geometry(to,WINDOW_GEOMETRY_CLIENT_ORIGIN,target))) return 0;
    if (source[2] || target[2]) {
        set_last_error(120); /* Mirrored coordinate spaces are not modeled. */
        return 0;
    }
    if (count && !guest_can_access(points,8ull*count,READ|WRITE)) {
        set_last_error(998);
        return 0;
    }
    offsets[0]=source[0]-target[0];
    offsets[1]=source[1]-target[1];
    for (uint32_t i=0;i<count;i++,points+=8) {
        uint32_t pt[2];
        guest_read(pt,points,sizeof(pt));
        pt[0]+=offsets[0]; pt[1]+=offsets[1]; /* Win32 LONG arithmetic */
        guest_write(points,pt,sizeof(pt));
    }
    return 1;
}

static uint32_t window_geometry(uint32_t hwnd,unsigned operation,uint64_t param,unsigned dpi)
{
    uint32_t words[4], offsets[2];
    if (operation==WINDOW_GEOMETRY_MAP_POINTS) {
        struct window_map_params args;
        if (!guest_can_access(param,sizeof(args),READ)) {
            set_last_error(998);
            return 0;
        }
        guest_read(&args,param,sizeof(args));
        if (args.dpi && args.dpi!=GUEST_DESKTOP_DPI) {
            set_last_error(120); /* guest desktop is fixed at 96 DPI */
            return 0;
        }
        if (!map_window_points(hwnd,(uint32_t)args.to,args.points,args.count,offsets)) return 0;
        return (offsets[0]&0xffff) | (offsets[1]<<16);
    }
    if (operation==WINDOW_GEOMETRY_CLIENT_TO_SCREEN || operation==WINDOW_GEOMETRY_SCREEN_TO_CLIENT) {
        if (!hwnd) {
            set_last_error(1400);
            return 0;
        }
        return operation==WINDOW_GEOMETRY_CLIENT_TO_SCREEN
            ? map_window_points(hwnd,0,param,1,offsets)
            : map_window_points(0,hwnd,param,1,offsets);
    }
    if (operation!=WINDOW_GEOMETRY_RECT && operation!=WINDOW_GEOMETRY_CLIENT_RECT) {
        set_last_error(87);
        return 0;
    }
    if (dpi && dpi!=GUEST_DESKTOP_DPI) {
        set_last_error(120);
        return 0;
    }
    if (!read_window_geometry(hwnd,operation,words)) return 0;
    if (!guest_can_access(param,sizeof(words),WRITE)) {
        set_last_error(998);
        return 0;
    }
    guest_write(param,words,sizeof(words));
    return 1;
}

static unsigned register_user_atom(uint64_t addr,unsigned chars)
{
    uint16_t name[GUEST_USER_ATOM_NAME_MAX];
    if (!chars || chars>GUEST_USER_ATOM_NAME_MAX) {
        set_last_error(87); /* ERROR_INVALID_PARAMETER */
        return 0;
    }
    if (!guest_can_access(addr,chars*2,READ)) {
        set_last_error(998); /* ERROR_NOACCESS */
        return 0;
    }
    guest_read(name,addr,chars*2);
    for (unsigned i=0;i<chars;++i) {
        if (!name[i]) {
            set_last_error(87);
            return 0;
        }
    }

    /* Wine recognizes #decimal integral atoms without consuming a slot. */
    if (name[0]=='#' && chars>1) {
        unsigned i=1, value=0;
        while (i<chars && name[i]>='0' && name[i]<='9') {
            if (value<0xc000) value=value*10+name[i]-'0';
            ++i;
        }
        if (i==chars) {
            if (value && value<0xc000) return value;
            set_last_error(87);
            return 0;
        }
    }
    unsigned result=gui_request(0,GUI_REGISTER_USER_ATOM,chars,addr);
    if (result>0xffff) {
        wine_set_error_status(result);
        return 0;
    }
    return result;
}

static unsigned register_clipboard_format(uint64_t addr)
{
    if (!addr) {
        set_last_error(87);
        return 0;
    }
    for (unsigned chars=0;chars<=GUEST_USER_ATOM_NAME_MAX;++chars) {
        uint16_t ch;
        uint64_t p=addr+2*chars;
        if (p<addr || !guest_can_access(p,2,READ)) {
            set_last_error(998);
            return 0;
        }
        guest_read(&ch,p,sizeof(ch));
        if (!ch) return register_user_atom(addr,chars);
    }
    set_last_error(87);
    return 0;
}

static unsigned register_window_message(uint64_t param)
{
    struct { uint16_t length,maximum; uint32_t padding; uint64_t buffer; } name;
    if (!param || !guest_can_access(param,sizeof(name),READ)) {
        set_last_error(param ? 998 : 87);
        return 0;
    }
    guest_read(&name,param,sizeof(name));
    if ((name.length&1) || name.length>name.maximum) {
        set_last_error(87);
        return 0;
    }
    if (name.buffer<0x10000) {
        if (name.buffer && name.buffer<0xc000) return name.buffer;
        set_last_error(87);
        return 0;
    }
    return register_user_atom(name.buffer,name.length/2);
}

static unsigned get_clipboard_format_name(uint32_t format,uint64_t out,int32_t capacity)
{
    if (format<0xc000 || format>0xffff) {
        set_last_error(87);
        return 0;
    }
    if (capacity<=0) {
        set_last_error(122); /* ERROR_INSUFFICIENT_BUFFER */
        return 0;
    }
    if (capacity>GUEST_USER_ATOM_NAME_MAX+1) capacity=GUEST_USER_ATOM_NAME_MAX+1;
    if (!guest_can_access(out,2*capacity,WRITE)) {
        set_last_error(998);
        return 0;
    }
    unsigned result=gui_request(format,GUI_GET_USER_ATOM_NAME,capacity,out);
    if (result>GUEST_USER_ATOM_NAME_MAX) {
        wine_set_error_status(result);
        return 0;
    }
    return result;
}

static unsigned read_dpi(uint64_t identity,unsigned op)
{
    if (op==WINDOW_DPI_PROCESS_CONTEXT) {
        if (identity==UINT64_MAX || !identity)
            return gui_request(1,GUI_THREAD_DPI_CONTEXT,0,0);
        set_last_error(6); /* No DPI context provider for other process handles. */
        return 0;
    }
    if (op!=WINDOW_DPI_VALUE && op!=WINDOW_DPI_CONTEXT) {
        set_last_error(87);
        return 0;
    }
    uint64_t scratch=gui_stack_packet(16);
    uint32_t words[4];
    if (!guest_can_access(scratch,sizeof(words),WRITE|READ)) {
        set_last_error(998);
        return 0;
    }
    if (!gui_request((uint32_t)identity,GUI_QUERY_WINDOW_DPI,0,scratch)) {
        set_last_error(1400);
        return 0;
    }
    guest_read(words,scratch,sizeof(words));
    return words[op];
}

static unsigned get_class_name(uint32_t hwnd,uint64_t output,int32_t capacity)
{
    if (capacity<=1) {
        set_last_error(122);
        return 0;
    }
    if (capacity>GUEST_USER_ATOM_NAME_MAX+1) capacity=GUEST_USER_ATOM_NAME_MAX+1;
    if (!guest_can_access(output,2*capacity,WRITE)) {
        set_last_error(998);
        return 0;
    }
    unsigned result=gui_request(hwnd,GUI_GET_WINDOW_CLASS_NAME,capacity,output);
    if (result==0xc0000008) {
        set_last_error(1400);
        return 0;
    }
    if (result>GUEST_USER_ATOM_NAME_MAX) {
        wine_set_error_status(result);
        return 0;
    }
    return result;
}

static unsigned get_class_name_native(uint32_t hwnd,uint32_t real,uint64_t param)
{
    if (real) {
        set_last_error(120); /* No builtin-class remapping in this slice. */
        return 0;
    }
    struct { uint16_t length,maximum; uint32_t padding; uint64_t buffer; } name;
    if (!guest_can_access(param,sizeof(name),READ)) {
        set_last_error(998);
        return 0;
    }
    guest_read(&name,param,sizeof(name));
    /* Wine writes the text but leaves UNICODE_STRING lengths untouched. */
    return get_class_name(hwnd,name.buffer,name.maximum/2);
}

static uint64_t guest_window_property(uint64_t hwnd,uint64_t key,uint64_t value,unsigned op)
{
    if (!hwnd || hwnd>UINT32_MAX) {
        set_last_error(1400); /* ERROR_INVALID_WINDOW_HANDLE */
        return 0;
    }
    if (!key || op>WINDOW_PROPERTY_REMOVE) {
        set_last_error(87);
        return 0;
    }
    /* A string is copied into the per-thread scratch before crossing the
     * worker boundary. Atom IDs and stored handles are scalar, never host
     * or foreign process pointers. */
    struct {
        uint64_t value;
        uint32_t atom, chars;
        uint16_t name[GUEST_USER_ATOM_NAME_MAX];
    } request={.value=op==WINDOW_PROPERTY_SET ? value : 0};
    if (key<=UINT16_MAX) request.atom=key;
    else {
        for (;;) {
            uint16_t ch;
            const uint64_t at=key+request.chars*2;
            if (at<key || !guest_can_access(at,2,READ)) {
                set_last_error(998);
                return 0;
            }
            guest_read(&ch,at,2);
            if (!ch) break;
            if (request.chars==GUEST_USER_ATOM_NAME_MAX) {
                set_last_error(87);
                return 0;
            }
            request.name[request.chars++]=ch;
        }
        if (!request.chars) {
            set_last_error(87);
            return 0;
        }
    }
    const uint64_t scratch=gui_stack_packet(sizeof(request));
    const unsigned bytes=16+request.chars*2;
    if (!guest_can_access(scratch,bytes,WRITE|READ)) {
        set_last_error(998);
        return 0;
    }
    guest_write(scratch,&request,bytes);
    const unsigned status=gui_request(hwnd,GUI_WINDOW_PROPERTY,op,scratch);
    if (status) {
        if (status==0xc0000008) set_last_error(1400);
        else wine_set_error_status(status);
        return 0;
    }
    if (op==WINDOW_PROPERTY_SET) return 1;
    guest_read(&value,scratch,sizeof(value));
    return value;
}

static int read_screen_snapshot(int32_t size[2],unsigned query)
{
    const uint64_t scratch=gui_stack_packet(8);
    if (!guest_can_access(scratch,8,READ|WRITE)) {
        set_last_error(998);
        return 0;
    }
    if (!gui_request(0,GUI_SCREEN_DIMENSION,query,scratch)) return 0;
    guest_read(size,scratch,8);
    return size[0]>0 && size[1]>0;
}

/* Execute models one primary monitor per guest desktop, not a host HWND
 * or adapter. Wine also starts its separate HMONITOR namespace at 1. */
static uint64_t guest_monitor(uint64_t arg1,uint64_t arg2,unsigned op)
{
    const uint64_t primary=1;
    if (op==GUEST_MONITOR_FROM_RECT) {
        int32_t rect[4], size[2];
        if (!guest_can_access(arg1,sizeof(rect),READ)) {
            set_last_error(998);
            return 0;
        }
        guest_read(rect,arg1,sizeof(rect));
        if (!read_screen_snapshot(size,SCREEN_DIMENSION_SNAPSHOT)) return 0;
        /* Wine treats inverted/empty rectangles as a single pixel at the
         * left/top origin; compare directly to avoid overflowing LONG. */
        const int empty=rect[2]<=rect[0] || rect[3]<=rect[1];
        const int origin_before_end=rect[0]<size[0] && rect[1]<size[1];
        const int overlaps=origin_before_end && (empty ?
            rect[0]>=0 && rect[1]>=0 : rect[2]>0 && rect[3]>0);
        return overlaps || ((uint32_t)arg2&3) ? primary : 0;
    }
    if (op==GUEST_MONITOR_GET_INFO) {
        struct monitor_info {
            uint32_t cb_size;
            int32_t monitor[4],work[4];
            uint32_t flags;
            uint16_t device[32];
        } info={.flags=1};
        _Static_assert(offsetof(struct monitor_info,device)==40 && sizeof(info)==104,
                       "Win32 MONITORINFO/MONITORINFOEXW layout");
        if (!guest_can_access(arg2,4,READ)) {
            set_last_error(998);
            return 0;
        }
        guest_read(&info.cb_size,arg2,4);
        if (info.cb_size!=offsetof(struct monitor_info,device) && info.cb_size!=sizeof(info)) return 0;
        int32_t size[2];
        if (arg1!=primary || !read_screen_snapshot(size,SCREEN_DIMENSION_SNAPSHOT)) {
            set_last_error(1461); /* ERROR_INVALID_MONITOR_HANDLE */
            return 0;
        }
        if (!guest_can_access(arg2,info.cb_size,WRITE)) {
            set_last_error(998);
            return 0;
        }
        info.monitor[2]=size[0];
        info.monitor[3]=size[1];
        if (!read_screen_snapshot(&info.work[2],SCREEN_DIMENSION_WORK)) {
            info.work[2]=size[0];
            info.work[3]=size[1];
        }
        const uint16_t device[]={'\\','\\','.','\\','D','I','S','P','L','A','Y','1',0};
        if (info.cb_size==sizeof(info))
            for (unsigned i=0;i<sizeof(device)/sizeof(*device);i++) info.device[i]=device[i];
        guest_write(arg2,&info,info.cb_size);
        return 1;
    }
    return 0;
}

static unsigned read_window_caption(uint32_t hwnd,uint64_t output,int32_t capacity)
{
    if (capacity<0) return 0;
    if (!capacity) {
        const uint64_t scratch=gui_stack_packet(16);
        uint32_t words[4];
        if (!guest_can_access(scratch,sizeof(words),WRITE|READ)) return 0;
        if (!gui_request(hwnd,GUI_READ_WINDOW_CAPTION,0,scratch)) {
            set_last_error(1400);
            return 0;
        }
        guest_read(words,scratch,sizeof(words));
        return words[0];
    }
    if (capacity>GUEST_WINDOW_CAPTION_MAX+1) capacity=GUEST_WINDOW_CAPTION_MAX+1;
    if (!guest_can_access(output,2*capacity,WRITE)) {
        set_last_error(998);
        return 0;
    }
    unsigned result=gui_request(hwnd,GUI_READ_WINDOW_CAPTION,capacity,output);
    if (result==0xc0000008) set_last_error(1400);
    else if (result>GUEST_WINDOW_CAPTION_MAX) wine_set_error_status(result);
    else return result;
    return 0;
}
static unsigned write_window_caption(uint32_t hwnd,uint64_t input)
{
    unsigned count=0;
    if (input) {
        for (;count<=GUEST_WINDOW_CAPTION_MAX;count++) {
            uint16_t chr;
            uint64_t at=input+count*2;
            if (at<input || !guest_can_access(at,2,READ)) {
                set_last_error(998);
                return 0;
            }
            guest_read(&chr,at,2);
            if (!chr) break;
        }
        if (count>GUEST_WINDOW_CAPTION_MAX) {
            set_last_error(87);
            return 0;
        }
    }
    const unsigned result=gui_request(hwnd,GUI_WRITE_WINDOW_CAPTION,count,input);
    if (result==0xc0000008) set_last_error(1400);
    else if (result) wine_set_error_status(result);
    return !result;
}
/* A default text message does not deliver a callback. The full Wine
 * USER32 WndProc is already executing and asks Win32u for the default
 * behavior. Any send/notify/callback selector stays unsupported. */
static int wine_default_caption_message(uint32_t hwnd,unsigned msg,uint64_t wparam,uint64_t lparam)
{
    const unsigned tid=window_query(hwnd,GUI_QUERY_WINDOW_THREAD,0);
    if (!tid) return 0;
    if (tid!=active->tid) {
        set_last_error(5);
        return 0;
    }
    switch (msg) {
    case 0x000c: /* WM_SETTEXT: integral resource IDs are not captions. */
        if (lparam && lparam<=0xffff) return 0;
        return write_window_caption(hwnd,lparam);
    case 0x000d: /* WM_GETTEXT */
        if (!wparam) return 0;
        return read_window_caption(hwnd,lparam,wparam>GUEST_WINDOW_CAPTION_MAX+1 ?
                                   GUEST_WINDOW_CAPTION_MAX+1 : (unsigned)wparam);
    case 0x000e: /* WM_GETTEXTLENGTH */
        return read_window_caption(hwnd,0,0);
    }
    return 0;
}
static unsigned query_gui_thread_info(uint32_t tid,uint64_t output)
{
    struct gui_thread_info64 {
        uint32_t size,flags;
        uint64_t windows[6];
        int32_t caret_rect[4];
    } info={0};
    _Static_assert(sizeof(info)==72 && offsetof(struct gui_thread_info64,caret_rect)==56,
                   "AMD64 GUITHREADINFO ABI");
    const uint64_t scratch=gui_stack_packet(48);
    uint32_t words[GUEST_GUI_THREAD_INFO_WORDS];
    if (!guest_can_access(output,4,READ)) {
        set_last_error(998);
        return 0;
    }
    guest_read(&info.size,output,4);
    if (info.size!=sizeof(info)) {
        set_last_error(87);
        return 0;
    }
    if (!guest_can_access(output,sizeof(info),WRITE) ||
        !guest_can_access(scratch,sizeof(words),WRITE|READ)) {
        set_last_error(998);
        return 0;
    }
    unsigned status=gui_request(0,GUI_QUERY_THREAD_INFO,tid,scratch);
    if (status) {
        wine_set_error_status(status);
        return 0;
    }
    guest_read(words,scratch,sizeof(words));
    info.flags=words[0];
    for (unsigned i=0;i<6;i++) info.windows[i]=words[1+i];
    for (unsigned i=0;i<4;i++) info.caret_rect[i]=(int32_t)words[7+i];
    guest_write(output,&info,sizeof(info));
    return 1;
}
static unsigned read_guest_keyboard_state(uint64_t output)
{
    if (!guest_can_access(output,256,WRITE)) {
        set_last_error(998);
        return 0;
    }
    const unsigned status=gui_request(0,GUI_KEYBOARD_STATE,GUEST_KEYBOARD_SNAPSHOT,output);
    if (status) {
        wine_set_error_status(status);
        return 0;
    }
    return 1;
}

static int16_t read_guest_key_state(uint32_t key)
{
    const unsigned result=gui_request(0,GUI_KEYBOARD_STATE,(key&255)+1,0);
    if (result>255) {
        wine_set_error_status(result);
        return 0;
    }
    return (int8_t)(result&0x81);
}
/* The virtual desktop stores the last-pressed bit separately from a
 * thread's queue toggle state. The Wine server consumes it on read. */
static unsigned read_guest_async_key_state(uint32_t key)
{
    if (key>=256) return 0; /* Includes negative INT arguments. */
    const unsigned state=gui_request(0,GUI_KEYBOARD_STATE,GUEST_ASYNC_KEYBOARD_BASE+key,0);
    if (state>255) return 0;
    return ((state&0x80)<<8) | ((state&0x40)>>6);
}
static unsigned read_guest_cursor_position(uint64_t point)
{
    if (!point) return 0;
    if (!guest_can_access(point,8,WRITE)) {
        set_last_error(998);
        return 0;
    }
    return gui_request(0,GUI_CURSOR_POSITION,0,point);
}
static unsigned build_guest_hwnd_list(uint32_t first,unsigned count,uint64_t output,uint64_t size,unsigned mode)
{
    if (mode<WINDOW_QUERY_CONTROL_SIBLINGS || mode>WINDOW_QUERY_DESCENDANT_WINDOWS)
        return 0xc000000d; /* STATUS_INVALID_PARAMETER */
    if ((mode==WINDOW_QUERY_DESKTOP_WINDOWS)==!!first)
        return 0xc0000008; /* STATUS_INVALID_HANDLE */
    struct sibling_list_io {
        uint64_t buffer;
        uint32_t capacity,required;
    } io={.buffer=output,.capacity=count};
    if (io.capacity>GUEST_WINDOW_SIBLING_LIMIT) io.capacity=GUEST_WINDOW_SIBLING_LIMIT;
    const uint64_t scratch=gui_stack_packet(sizeof(io));
    if (!guest_can_access(size,4,WRITE) ||
        (io.capacity && !guest_can_access(output,io.capacity*8,WRITE)) ||
        !guest_can_access(scratch,sizeof(io),WRITE|READ)) return 0xc0000005;
    guest_write(scratch,&io,sizeof(io));
    const unsigned status=gui_request(first,GUI_QUERY_WINDOW_RELATION,mode,scratch);
    if (!status || status==0xc0000023) {
        guest_read(&io,scratch,sizeof(io));
        guest_write(size,&io.required,4);
    }
    return status;
}
enum { EXECUTE_SOFTWARE_STALE_ENTRY = -4096 };
static void dispatch_guest_exception(unsigned code,uintptr_t ip);
static unsigned strict_handle_policy;
unsigned guest_dynamic_code_policy;
static unsigned guest_signature_policy;

/* The portable runtime trusts its own system providers only. There is no
 * host certificate store or Authenticode assertion for filesystem images. */
EXPORT("systemImagesOnly") unsigned guest_system_images_only(void)
{
    return __atomic_load_n(&guest_signature_policy,__ATOMIC_ACQUIRE);
}

static unsigned process_mitigation(unsigned set,unsigned policy,uintptr_t buffer)
{
    unsigned *state=policy==2 ? &guest_dynamic_code_policy : /* ProcessDynamicCodePolicy */
                    policy==3 ? &strict_handle_policy : /* ProcessStrictHandleCheckPolicy */
                    policy==8 ? &guest_signature_policy : NULL; /* ProcessSignaturePolicy */
    if (!state) return 50;
    if (!guest_can_access(buffer,4,set ? READ : WRITE)) return 998;
    unsigned previous=__atomic_load_n(state,__ATOMIC_ACQUIRE);
    if (set) {
        unsigned flags;
        guest_read(&flags,buffer,4);
        if (policy==3 && flags && flags!=3) return 87;
        if (policy!=3 && (flags&~1u)) return 50;
        do {
            if (previous && flags!=previous) return 5;
        } while (!__atomic_compare_exchange_n(state,&previous,flags,0,
                                               __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE));
    } else guest_write(buffer,&previous,4);
    return 0;
}

static void check_invalid_close(unsigned status)
{
    if (status==0xc0000008 && (__atomic_load_n(&strict_handle_policy,__ATOMIC_ACQUIRE)&1))
        dispatch_guest_exception(status,regs.rip);
}

/* Wine KERNELBASE_lstrlenA/W catch page faults and report an invalid
 * parameter. Check one guest page at a time, including unaligned UTF-16. */
static size_t guest_string_bytes(uintptr_t address, unsigned unit)
{
    uintptr_t start=address;
    for (;;) {
        unsigned char data[256];
        unsigned bytes = 4096 - (address & 4095);
        if (bytes > sizeof(data)) bytes = sizeof(data);
        bytes -= bytes % unit;
        if (!bytes) bytes = unit;
        if (!guest_can_access(address,bytes,READ)) { set_last_error(87); return 0; }
        guest_read(data,address,bytes);
        unsigned i = 0;
        while (i < bytes && (data[i] || (unit == 2 && data[i+1]))) i += unit;
        if (i < bytes) return address-start+i+unit; /* include terminator, zero means fault */
        address += bytes;
    }
}

/* Wine kernel32/virtual.c catches invalid pointers. Keep memmove semantics
 * across discontiguous guest pages, including overlapping lstrcpyA. */
static uintptr_t guest_lstrcopy(uintptr_t dst,uintptr_t src,unsigned unit,int append)
{
    uintptr_t out=dst;
    if (append) {
        size_t prefix=guest_string_bytes(dst,unit);
        if (!prefix) return 0;
        out+=prefix-unit;
    }
    size_t bytes=guest_string_bytes(src,unit);
    if (!bytes) return 0;
    if (!guest_can_access(out,bytes,WRITE)) { set_last_error(87); return 0; }
    unsigned char buffer[256];
    int backwards=out>src && out-src<bytes;
    for (size_t copied=0;copied<bytes;) {
        size_t n=bytes-copied;
        if (n>sizeof(buffer)) n=sizeof(buffer);
        size_t offset=backwards ? bytes-copied-n : copied;
        guest_read(buffer,src+offset,n);
        guest_write(out+offset,buffer,n);
        copied+=n;
    }
    return dst;
}

/* Both guest ABIs call the same Wine functions. Keep this group limited to
 * operations without callbacks, structured arguments or stack switching. */
static uint64_t wine_leaf(unsigned service, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    switch (service) {
    /* Wine kernel32/virtual.c probes the first and last byte and each
     * page between them under SEH. Ask the guest page tables for the
     * same access without touching page contents or raising a host trap.
     * IsBadCodePtr tests one readable byte, including a data page. */
    case BAD_READ_PTR: return b && !guest_can_access(a,b,READ);
    case BAD_WRITE_PTR: return b && !guest_can_access(a,b,READ|WRITE);
    case BAD_CODE_PTR: return !guest_can_access(a,1,READ);
    case LSTRLEN_A:
    case LSTRLEN_W: {
        unsigned unit=service==LSTRLEN_W ? 2 : 1;
        size_t bytes=guest_string_bytes(a,unit);
        return bytes ? (unsigned)(bytes/unit-1) : 0;
    }
    case LSTRCPY_A: return guest_lstrcopy(a,b,1,0);
    case LSTRCPY_W: return guest_lstrcopy(a,b,2,0);
    case LSTRCAT_A: return guest_lstrcopy(a,b,1,1);
    case LSTRCAT_W: return guest_lstrcopy(a,b,2,1);
    case GET_HEAP: return process_heap_handle();
    case HEAP_ALLOC: return heap_alloc(a,b,c);
    case HEAP_REALLOC: return heap_realloc(a,b,c,d);
    case HEAP_FREE: return heap_free(a,b,c);
    case HEAP_SIZE: return heap_size(a,b,c);
    case LAST_ERROR: return last_error();
    case RTL_SET_LAST_ERROR: set_last_error(a); return 0;
    case CURRENT_PID: return current_pid();
    case CURRENT_TID: return current_tid();
    case DISPLAY_TICKS: return (uint32_t)display_ticks();
    case RTL_QUERY_PERFORMANCE_COUNTER: return a && !query_performance_counter(a,0);
    case RTL_QUERY_PERFORMANCE_FREQUENCY: return a && !query_performance_counter(0,a);
    default: return 0xc000001c;
    }
}

static unsigned transfer_file(unsigned service, uint64_t handle, uint64_t buffer, unsigned count,
                              uint64_t transferred, uint64_t overlapped, unsigned word_size)
{
    int writing=service==WRITE_FILE;
    int pipe=PIPE_HANDLE(handle);
    int file=DISK_HANDLE(handle);
    int error=overlapped && !pipe && !file ? 87 :
        (writing ? file_write : file_read)(handle,buffer,count,transferred,overlapped,word_size);
    if (error) set_error(error);
    return !error;
}

static int wow64_leaf_call(unsigned cleanup)
{
    const unsigned service=(uint32_t)regs.gpr[0];
    if (service>=IMPORT_COUNT) return -CPU_BREAKPOINT;
    unsigned count;
    switch (service) {
    case WRITE_FILE: case READ_FILE: count=5; break;
    case GUI_REQUEST: count=4; break;
    case DISPLAY_AUDIO: count=2; break;
    default:
        if (!wow64_leaf[service]) return -CPU_BREAKPOINT;
        count=wow64_leaf[service]-1;
    }
    uint32_t args[5]={0};
    const unsigned bytes=count*sizeof(*args);
    /* Private GUI and audio functions use cdecl. Reject a mismatched
     * return slot before reading arguments or invoking the provider. */
    if (cleanup!=((service==DISPLAY_AUDIO || service==GUI_REQUEST) ? 0 : bytes))
        return -CPU_BREAKPOINT;
    /* The stub tail-jumps here with just the caller's return address. */
    const uint64_t address=(uint32_t)regs.gpr[4]+4ull;
    if (bytes) {
        if (address+bytes>UINT32_MAX+1ull) guest_fault(address,READ);
        guest_read(args,address,bytes);
    }
    if (service==GUI_REQUEST) {
        /* Only the graphics packet has the same representation and
         * dispatch in both modes. Window calls may deliver guest APCs. */
        if (args[1]!=0xffff0101u) return -CPU_BREAKPOINT;
        regs.gpr[0]=gui_request(args[0],args[1],args[2],args[3]);
        return 0;
    }
    if (service==DISPLAY_AUDIO) {
        regs.gpr[0]=display_audio(args[0],args[1]);
        return 0;
    }
    if (service==READ_FILE || service==WRITE_FILE) {
        /* Async providers retain the original guest OVERLAPPED until
         * completion. Its two size_t fields and HANDLE are four bytes. */
        regs.gpr[0]=transfer_file(service,args[0],args[1],args[2],args[3],args[4],4);
        return 0;
    }
    if ((service==BAD_READ_PTR || service==BAD_WRITE_PTR) && (uint64_t)args[0]+args[1]>UINT32_MAX+1ull) {
        regs.gpr[0]=1;
        return 0;
    }
    uint64_t result=wine_leaf(service,args[0],args[1],args[2],args[3]);
    /* Preserve the host adapter's ptr32 overflow check for pointer results. */
    if ((service==GET_HEAP || service==HEAP_ALLOC || service==HEAP_REALLOC) && result>UINT32_MAX)
        exit_process(534); /* ERROR_ARITHMETIC_OVERFLOW */
    regs.gpr[0]=(uint32_t)result;
    return 0;
}

static int deliver_memory_fault(uint64_t address,unsigned access);
WINE_IMPORT("deferred_import_at") extern uintptr_t deferred_import_at(uintptr_t address);
static void unhandled_memory_fault(void);

enum { BATCH_LEAVES = 1, YIELD_WORKER_WAITS = 2 };
static int step(int allow_breakpoint_dispatch, unsigned flags) {
    const uint64_t start = active->icount;
    const uint64_t quantum = 50000;
resume:
    mapping_checkpoint();
    if (active->software_entry_pc) {
        const uint64_t pc=active->software_entry_pc;
        active->software_entry_pc=0;
        /* The upcoming first instruction holds the ordinary worker map read
         * lease. Do not follow a recycled guest VA after the proof lock ends. */
        if (active->software_map_version!=mapping_version || regs.rip!=pc ||
            !guest_can_access(pc,1,EXEC)) return EXECUTE_SOFTWARE_STALE_ENTRY;
    }
    unsigned event;
    const uint64_t leaves = active->builtin_leaf_calls;
    uint64_t breakpoint_opcode=0,slot;
    {
#ifdef EXECUTE_PULMU_CPU
        struct execution_cpu *entry = &active->processor;
        process_cpu *cpu = (process_cpu *)entry->storage;
#else
        struct execution_cpu *entry = acquire_cpu();
        process_cpu *cpu = (process_cpu *)entry->storage;
        if (entry->flush_end) {
            cpu_flush(cpu,entry->flush_start,entry->flush_end);
            entry->flush_end=0;
        }
#endif
        cpu->budget = quantum - (active->icount - start);
        cpu->icount = active->icount;
        entry->section_count=0;
        const double cpu_start = active->trace_pulmu ? pulmu_clock() : 0;
        event = execute_x64_run(cpu,&regs,&active->tsc_offset);
        if (active->trace_pulmu) active->cpu_ms += pulmu_clock() - cpu_start;
        if (entry->section_count) release_section_pages(entry,cpu);
        active->icount = cpu->icount;
#ifndef EXECUTE_PULMU_CPU
        /* RDRAND and RDSEED retire before yielding. Complete the saved
         * destination and flags while we still own this CPU. */
        if (event==KW_EV_ENTROPY) {
            uint64_t value=0;
            unsigned success=cpu_entropy(&value);
            kw_x64_complete_entropy(cpu,&regs,value,success);
            __atomic_store_n(&entry->busy,0,__ATOMIC_RELEASE);
            return 0;
        }
#endif
        process_event detail = cpu->ev;
        if (event==CPU_BREAKPOINT) breakpoint_opcode=detail.insn;
#ifndef EXECUTE_PULMU_CPU
        __atomic_store_n(&entry->busy,0,__ATOMIC_RELEASE);
#else
        if (event==CPU_EXCEPTION) {
            if (!allow_breakpoint_dispatch || regs.is_compat || active->software_dispatching)
                exit_process(detail.insn);
            dispatch_guest_exception(detail.insn,regs.rip);
            return 0;
        }
#endif
        if (event == CPU_FAULT) {
            const unsigned access=1u << detail.access;
            if (access==WRITE && mark_guest_write_watch(detail.addr)) return 0;
            if (access!=EXEC && detail.addr>=active->stack_bottom && detail.addr<active->stack_limit) {
                uint32_t status=grow_guest_stack(active->teb,active->stack_bottom,&active->stack_limit,detail.addr);
                if (!status) return 0;
                guest_memory_fault(detail.addr,access,status);
            }
            /* Calls through a delayed missing import are loader diagnostics.
             * SEH would turn them into access violations and can recurse if
             * the exception reporter itself calls a missing function. */
            if (access==EXEC && deferred_import_at(detail.addr)) guest_fault(detail.addr,access);
            if (allow_breakpoint_dispatch && !regs.is_compat && !active->software_dispatching &&
                deliver_memory_fault(detail.addr,access)) return 0;
            guest_fault(detail.addr,access);
        }
        if (event == CPU_SYSCALL && regs.rip) {
            const uint64_t number=regs.gpr[0];
            if (software_raise_ntdll_base && !regs.is_compat && number<sizeof(nt_service)/sizeof(*nt_service)) {
                /* The table belongs to our embedded ntdll. Resolve guest PE
                 * implementations through the same loader as a named call. */
                if (nt_service[number].ordinal) {
                    unsigned saved=last_error();
                    uint64_t pc=get_proc_address(software_raise_ntdll_base,nt_service[number].ordinal);
                    set_last_error(saved);
                    regs.gpr[0]=pc ? (uint32_t)enter_guest_with_stack(pc,regs.gpr[10],regs.gpr[2],
                        regs.gpr[8],regs.gpr[9],nt_service[number].stack_args) : 0xc000007a;
                    return 0;
                }
                regs.gpr[1]=regs.gpr[10];
                slot=2+2*nt_service[number].gate;
                goto dispatch_service;
            }
            for (unsigned op=0;op<COMPOSITION_OPERATION_COUNT;op++) if (regs.rip==composition_pc[op]) {
                regs.gpr[0]=composition_request(op,regs.gpr[10],regs.gpr[2],regs.gpr[8]);
                return 0;
            }
            if (regs.rip==composition_input_pc[0] || regs.rip==composition_input_pc[1]) {
                regs.gpr[0]=composition_input_request(regs.rip==composition_input_pc[1],regs.gpr[10],regs.gpr[2]);
                return 0;
            }
            if (regs.rip==native_dxgk_feature_pc) {
                regs.gpr[0]=query_guest_dxgk_feature(regs.gpr[10]);
                return 0;
            }
            if (regs.rip==native_dxgk_enum_adapters_pc) {
                regs.gpr[0]=enumerate_guest_dxgk_adapters(regs.gpr[10]);
                return 0;
            }
            for (unsigned op=0;op<WARP_KMT_OPERATIONS;op++) {
                if (regs.rip==__atomic_load_n(&warp_kmt_pcs[op],__ATOMIC_ACQUIRE)) {
                    regs.gpr[0]=dispatch_warp_kmt(op,regs.gpr[10]);
                    return 0;
                }
            }
            // Wine's own NtUserCallHwnd export, not an arbitrary raw syscall.
            if (regs.rip == wine_win32u_pc[WINE_CALL_HWND] &&
                (uint32_t)regs.gpr[0] == WINE_NTUSER_CALL_HWND_SERVICE) {
                const uint32_t selector = regs.gpr[2];
                uint64_t hwnd = regs.gpr[10];
                if (selector == WINE_NTUSER_IS_WINDOW_SELECTOR) {
                    unsigned present = hwnd && gui_request((uint32_t)hwnd,GUI_IS_WINDOW,0,0);
                    if (hwnd && !present) set_last_error(1400); /* ERROR_INVALID_WINDOW_HANDLE */
                    regs.gpr[0] = present;
                    return 0;
                }
                if (selector==WINE_IS_WINDOW_UNICODE_SELECTOR) {
                    regs.gpr[0]=hwnd<=UINT32_MAX && window_query(hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_UNICODE);
                    return 0;
                }
                if (selector==WINE_GET_FULL_WINDOW_HANDLE_SELECTOR) {
                    regs.gpr[0]=window_query(hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_FULL_HANDLE);
                    return 0;
                }
                if (selector==WINE_GET_LAST_ACTIVE_POPUP_SELECTOR) {
                    const uint32_t popup=window_query(hwnd,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_LAST_ACTIVE_POPUP);
                    regs.gpr[0]=popup ? popup : hwnd;
                    return 0;
                }
                if (selector==WINE_GET_WINDOW_TEXT_LENGTH_SELECTOR) {
                    regs.gpr[0]=read_window_caption(hwnd,0,0);
                    return 0;
                }
                if (selector==WINE_GET_DPI_FOR_WINDOW_SELECTOR || selector==WINE_GET_WINDOW_DPI_CONTEXT_SELECTOR) {
                    regs.gpr[0]=read_dpi(hwnd,selector==WINE_GET_DPI_FOR_WINDOW_SELECTOR ? WINDOW_DPI_VALUE : WINDOW_DPI_CONTEXT);
                    return 0;
                }
                unsigned relation=selector==WINE_GET_PARENT_SELECTOR ? WINDOW_QUERY_PARENT :
                    selector==WINE_IS_WINDOW_VISIBLE_SELECTOR ? WINDOW_QUERY_VISIBLE :
                    selector==WINE_IS_WINDOW_ENABLED_SELECTOR ? WINDOW_QUERY_ENABLED : 0;
                if (relation) {
                    regs.gpr[0]=window_query(hwnd,GUI_QUERY_WINDOW_RELATION,relation);
                    return 0;
                }
                if (selector == EXECUTE_IS_WINDOW_IN_DESTROY_SELECTOR) {
                    regs.gpr[0] = hwnd && gui_request((uint32_t)hwnd,GUI_IS_WINDOW_IN_DESTROY,0,0);
                    return 0;
                }
            }
            if (regs.rip == wine_win32u_pc[WINE_CALL_HWND_PARAM] &&
                (uint32_t)regs.gpr[0] == WINE_NTUSER_CALL_HWND_PARAM_SERVICE) {
                const uint32_t selector = regs.gpr[8];
                if (selector==WINE_GET_WINDOW_RECT_SELECTOR || selector==WINE_GET_CLIENT_RECT_SELECTOR) {
                    const uint64_t args=regs.gpr[2];
                    if (!guest_can_access(args,12,READ)) {
                        set_last_error(998);
                        regs.gpr[0]=0;
                    } else {
                        uint64_t output;
                        uint32_t dpi;
                        guest_read(&output,args,sizeof(output));
                        guest_read(&dpi,args+8,sizeof(dpi));
                        regs.gpr[0]=window_geometry(regs.gpr[10],selector==WINE_GET_WINDOW_RECT_SELECTOR ?
                            WINDOW_GEOMETRY_RECT : WINDOW_GEOMETRY_CLIENT_RECT,output,dpi);
                    }
                    return 0;
                }
                if (selector==WINE_MAP_WINDOW_POINTS_SELECTOR || selector==WINE_CLIENT_TO_SCREEN_SELECTOR ||
                    selector==WINE_SCREEN_TO_CLIENT_SELECTOR) {
                    const unsigned operation=selector==WINE_MAP_WINDOW_POINTS_SELECTOR ? WINDOW_GEOMETRY_MAP_POINTS :
                        selector==WINE_CLIENT_TO_SCREEN_SELECTOR ? WINDOW_GEOMETRY_CLIENT_TO_SCREEN : WINDOW_GEOMETRY_SCREEN_TO_CLIENT;
                    regs.gpr[0]=window_geometry(regs.gpr[10],operation,regs.gpr[2],GUEST_DESKTOP_DPI);
                    return 0;
                }
                if (selector==WINE_IS_CHILD_SELECTOR) {
                    regs.gpr[0]=regs.gpr[10]<=UINT32_MAX &&
                        gui_request(regs.gpr[10],GUI_IS_CHILD_WINDOW,regs.gpr[2],0);
                    return 0;
                }
                if (selector==WINE_GET_WINDOW_THREAD_SELECTOR) {
                    regs.gpr[0]=window_query(regs.gpr[10],GUI_QUERY_WINDOW_THREAD,regs.gpr[2]);
                    return 0;
                }
                if (selector==WINE_GET_WINDOW_RELATIVE_SELECTOR) {
                    if ((uint32_t)regs.gpr[2]<=6) {
                        regs.gpr[0]=window_query(regs.gpr[10],GUI_QUERY_WINDOW_RELATION,regs.gpr[2]);
                    } else {
                        set_last_error(87);
                        regs.gpr[0]=0;
                    }
                    return 0;
                }
                if (selector==WINE_GET_WINDOW_LONG_A || selector==WINE_GET_WINDOW_LONG_W ||
                    selector==WINE_GET_WINDOW_LONG_PTR_A || selector==WINE_GET_WINDOW_LONG_PTR_W) {
                    const int32_t offset = regs.gpr[2];
                    if (offset == -21 || offset == -20 || offset == -16 || offset == -12 || offset == -8) {
                        regs.gpr[0]=window_style_long(regs.gpr[10],offset,0,0);
                        return 0;
                    }
                }
            }
            if (((int32_t)regs.gpr[2] == -21 || (int32_t)regs.gpr[2] == -20 || (int32_t)regs.gpr[2] == -16) &&
                ((regs.rip == wine_win32u_pc[WINE_SET_WINDOW_LONG] &&
                  (uint32_t)regs.gpr[0] == WINE_NTUSER_SET_WINDOW_LONG_SERVICE) ||
                 (regs.rip == wine_win32u_pc[WINE_SET_WINDOW_LONG_PTR] &&
                  (uint32_t)regs.gpr[0] == WINE_NTUSER_SET_WINDOW_LONG_PTR_SERVICE))) {
                regs.gpr[0]=window_style_long(regs.gpr[10],regs.gpr[2],regs.gpr[8],1);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_REGISTER_WINDOW_MESSAGE] &&
                (uint32_t)regs.gpr[0]==WINE_REGISTER_WINDOW_MESSAGE_SERVICE) {
                regs.gpr[0]=register_window_message(regs.gpr[10]);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_GET_CLIPBOARD_FORMAT_NAME] &&
                (uint32_t)regs.gpr[0]==WINE_GET_CLIPBOARD_FORMAT_NAME_SERVICE) {
                regs.gpr[0]=get_clipboard_format_name(regs.gpr[10],regs.gpr[2],regs.gpr[8]);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_GET_PROCESS_DPI_CONTEXT] &&
                (uint32_t)regs.gpr[0]==WINE_GET_PROCESS_DPI_CONTEXT_SERVICE) {
                regs.gpr[0]=read_dpi(regs.gpr[10],WINDOW_DPI_PROCESS_CONTEXT);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_GET_CLASS_NAME] &&
                (uint32_t)regs.gpr[0]==WINE_GET_CLASS_NAME_SERVICE) {
                regs.gpr[0]=get_class_name_native(regs.gpr[10],regs.gpr[2],regs.gpr[8]);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_GET_FOREGROUND_WINDOW] &&
                (uint32_t)regs.gpr[0]==WINE_GET_FOREGROUND_WINDOW_SERVICE) {
                regs.gpr[0]=input_window(WINDOW_INPUT_FOREGROUND);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_GET_THREAD_STATE] &&
                (uint32_t)regs.gpr[0]==WINE_GET_THREAD_STATE_SERVICE) {
                const unsigned query=regs.gpr[10];
                if (query==WINE_THREAD_STATE_FOCUS_WINDOW || query==WINE_THREAD_STATE_ACTIVE_WINDOW) {
                    regs.gpr[0]=input_window(query==WINE_THREAD_STATE_FOCUS_WINDOW ?
                                          WINDOW_INPUT_FOCUS : WINDOW_INPUT_ACTIVE);
                    return 0;
                }
            }
            if (regs.rip == wine_win32u_pc[WINE_GET_WINDOW_TEXT] &&
                (uint32_t)regs.gpr[0]==WINE_GET_WINDOW_TEXT_SERVICE) {
                const int32_t count=regs.gpr[8];
                regs.gpr[0]=count>0 ? read_window_caption(regs.gpr[10],regs.gpr[2],count) : 0;
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_QUERY_WINDOW] &&
                (uint32_t)regs.gpr[0]==WINE_QUERY_WINDOW_SERVICE &&
                (uint32_t)regs.gpr[2]==WINE_WINDOW_IS_HUNG_CLASS) {
                regs.gpr[0]=regs.gpr[10]<=UINT32_MAX &&
                    window_query(regs.gpr[10],GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_HUNG);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_BUILD_HWND_LIST] &&
                (uint32_t)regs.gpr[0]==WINE_BUILD_HWND_LIST_SERVICE) {
                if (regs.gpr[4]>UINT64_MAX-72 || !guest_can_access(regs.gpr[4]+40,32,READ)) {
                    regs.gpr[0]=0xc0000005;
                    return 0;
                }
                /* The pinned Wine implementation ignores non_immersive.
                 * Scope the remaining ABI to lists on the current desktop,
                 * with no explicit HDESK or thread filter. */
                if (regs.gpr[10] || (uint32_t)stack_argument(40)) {
                    regs.gpr[0]=0xc00000bb;
                    return 0;
                }
                const unsigned mode=!regs.gpr[2] ? WINDOW_QUERY_DESKTOP_WINDOWS :
                    (uint32_t)regs.gpr[8] ? WINDOW_QUERY_DESCENDANT_WINDOWS : WINDOW_QUERY_CONTROL_SIBLINGS;
                regs.gpr[0]=build_guest_hwnd_list(regs.gpr[2],stack_argument(48),
                    stack_argument(56),stack_argument(64),mode);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_SET_FOCUS] &&
                (uint32_t)regs.gpr[0]==WINE_SET_FOCUS_SERVICE) {
                regs.gpr[0]=change_guest_focus(regs.gpr[10]);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_GET_KEYBOARD_STATE] &&
                (uint32_t)regs.gpr[0]==WINE_GET_KEYBOARD_STATE_SERVICE) {
                regs.gpr[0]=read_guest_keyboard_state(regs.gpr[10]);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_GET_KEY_STATE] &&
                (uint32_t)regs.gpr[0]==WINE_GET_KEY_STATE_SERVICE) {
                regs.gpr[0]=read_guest_key_state(regs.gpr[10]);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_GET_ASYNC_KEY_STATE] &&
                (uint32_t)regs.gpr[0]==WINE_GET_ASYNC_KEY_STATE_SERVICE) {
                regs.gpr[0]=read_guest_async_key_state(regs.gpr[10]);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_GET_CURSOR_POS] &&
                (uint32_t)regs.gpr[0]==WINE_GET_CURSOR_POS_SERVICE) {
                regs.gpr[0]=read_guest_cursor_position(regs.gpr[10]);
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_CREATE_COMPATIBLE_DC] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_CREATE_COMPATIBLE_DC_SERVICE) {
                regs.gpr[0]=wine_gdi_memory_owned() ? wine_gdi_create_dc(regs.gpr[10]) : 0;
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_DELETE_OBJECT_APP] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_DELETE_OBJECT_APP_SERVICE) {
                regs.gpr[0]=wine_gdi_memory_owned() ? wine_gdi_delete_object(regs.gpr[10]) : 0;
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_CREATE_DIB_SECTION] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_CREATE_DIB_SECTION_SERVICE) {
                regs.gpr[0]=0;
                const uint64_t rsp=regs.gpr[4];
                uint64_t args[5];
                if (wine_gdi_memory_owned() && rsp<VA_LIMIT && guest_can_access(rsp+0x28,sizeof(args),READ)) {
                    guest_read(args,rsp+0x28,sizeof(args));
                    regs.gpr[0]=wine_gdi_create_dib(regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],args);
                }
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_SELECT_BITMAP] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_SELECT_BITMAP_SERVICE) {
                regs.gpr[0]=wine_gdi_memory_owned() ? wine_gdi_select_bitmap(regs.gpr[10],regs.gpr[2]) : 0;
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_GET_DC_DWORD] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_GET_DC_DWORD_SERVICE &&
                (uint32_t)regs.gpr[2] == EXECUTE_WINE_GDI_BACKING_SCALE_SELECTOR) {
                regs.gpr[0]=wine_gdi_memory_owned() ? wine_gdi_get_backing_scale(regs.gpr[10],regs.gpr[8]) : 0;
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_GET_OBJECT] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_GET_OBJECT_SERVICE) {
                regs.gpr[0]=wine_gdi_memory_owned() ?
                    wine_gdi_get_bitmap_object(regs.gpr[10],(int32_t)regs.gpr[2],regs.gpr[8]) : 0;
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_GET_DC_OBJECT] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_GET_DC_OBJECT_SERVICE) {
                regs.gpr[0]=wine_gdi_memory_owned() ?
                    wine_gdi_get_dc_bitmap(regs.gpr[10],(uint32_t)regs.gpr[2]) : 0;
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_ADD_MEM_FONT] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_ADD_MEM_FONT_SERVICE) {
                regs.gpr[0]=0;
                if (wine_gdi_memory_owned() && !regs.gpr[8] && !(uint32_t)regs.gpr[9] &&
                    regs.gpr[4]<VA_LIMIT && guest_can_access(regs.gpr[4]+40,8,READ))
                    regs.gpr[0]=wine_gdi_add_mem_font(regs.gpr[10],(uint32_t)regs.gpr[2],stack_argument(40));
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_REMOVE_MEM_FONT] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_REMOVE_MEM_FONT_SERVICE) {
                regs.gpr[0]=wine_gdi_memory_owned() ? wine_gdi_remove_mem_font(regs.gpr[10]) : 0;
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_CREATE_FONT] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_CREATE_FONT_SERVICE) {
                regs.gpr[0]=0;
                if (wine_gdi_memory_owned() && !(uint32_t)regs.gpr[8] && !(uint32_t)regs.gpr[9] &&
                    regs.gpr[4]<VA_LIMIT && guest_can_access(regs.gpr[4]+40,8,READ) && !stack_argument(40))
                    regs.gpr[0]=wine_gdi_create_font(regs.gpr[10],(uint32_t)regs.gpr[2]);
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_SELECT_FONT] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_SELECT_FONT_SERVICE) {
                regs.gpr[0]=wine_gdi_memory_owned() ? wine_gdi_select_font(regs.gpr[10],regs.gpr[2]) : 0;
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_GET_TEXT_METRICS] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_GET_TEXT_METRICS_SERVICE) {
                regs.gpr[0]=wine_gdi_memory_owned() && !(uint32_t)regs.gpr[8] ?
                    wine_gdi_get_text_metrics(regs.gpr[10],regs.gpr[2]) : 0;
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_GET_FONT_DATA] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_GET_FONT_DATA_SERVICE) {
                regs.gpr[0]=UINT32_MAX;
                if (wine_gdi_memory_owned() && regs.gpr[4]<VA_LIMIT && guest_can_access(regs.gpr[4]+40,8,READ))
                    regs.gpr[0]=wine_gdi_get_font_data(regs.gpr[10],(uint32_t)regs.gpr[2],
                        (uint32_t)regs.gpr[8],regs.gpr[9],(uint32_t)stack_argument(40));
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_GET_GLYPH_INDICES] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_GET_GLYPH_INDICES_SERVICE) {
                regs.gpr[0]=UINT32_MAX;
                if (wine_gdi_memory_owned() && regs.gpr[4]<VA_LIMIT && guest_can_access(regs.gpr[4]+40,8,READ))
                    regs.gpr[0]=wine_gdi_glyph_indices(regs.gpr[10],regs.gpr[2],
                        (int32_t)regs.gpr[8],regs.gpr[9],(uint32_t)stack_argument(40));
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_GET_GLYPH_OUTLINE] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_GET_GLYPH_OUTLINE_SERVICE) {
                regs.gpr[0]=UINT32_MAX;
                if (wine_gdi_memory_owned() && regs.gpr[4]<VA_LIMIT &&
                    guest_can_access(regs.gpr[4]+40,32,READ) && !(uint32_t)stack_argument(64))
                    regs.gpr[0]=wine_gdi_glyph_outline(regs.gpr[10],(uint32_t)regs.gpr[2],
                        (uint32_t)regs.gpr[8],regs.gpr[9],(uint32_t)stack_argument(40),
                        stack_argument(48),stack_argument(56));
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_GET_TEXT_FACE] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_GET_TEXT_FACE_SERVICE) {
                regs.gpr[0]=wine_gdi_memory_owned() && !(uint32_t)regs.gpr[9] ?
                    wine_gdi_get_text_face(regs.gpr[10],(int32_t)regs.gpr[2],regs.gpr[8]) : 0;
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_GET_TEXT_EXTENT] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_GET_TEXT_EXTENT_SERVICE) {
                regs.gpr[0]=0;
                if (wine_gdi_memory_owned() && regs.gpr[4]<VA_LIMIT &&
                    guest_can_access(regs.gpr[4]+40,32,READ) && !stack_argument(40) && !stack_argument(48))
                    regs.gpr[0]=wine_gdi_get_text_extent(regs.gpr[10],regs.gpr[2],
                        (int32_t)regs.gpr[8],stack_argument(56),(uint32_t)stack_argument(64));
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_EXT_TEXT_OUT] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_EXT_TEXT_OUT_SERVICE) {
                regs.gpr[0]=0;
                if (wine_gdi_memory_owned() && regs.gpr[4]<VA_LIMIT &&
                    guest_can_access(regs.gpr[4]+40,40,READ) &&
                    !stack_argument(64) && !(uint32_t)stack_argument(72))
                    regs.gpr[0]=wine_gdi_raster_text(regs.gpr[10],(int32_t)regs.gpr[2],
                        (int32_t)regs.gpr[8],(uint32_t)regs.gpr[9],
                        stack_argument(40),stack_argument(48),(uint32_t)stack_argument(56));
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_GET_AND_SET_DC_DWORD] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_GET_AND_SET_DC_DWORD_SERVICE) {
                regs.gpr[0]=wine_gdi_memory_owned() ?
                    wine_gdi_set_dc_color(regs.gpr[10],(uint32_t)regs.gpr[2],
                                          (uint32_t)regs.gpr[8],regs.gpr[9]) : 0;
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_BITBLT] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_BITBLT_SERVICE) {
                regs.gpr[0]=0;
                if (wine_gdi_memory_owned() && regs.gpr[4]<VA_LIMIT &&
                    guest_can_access(regs.gpr[4]+40,56,READ))
                    regs.gpr[0]=wine_gdi_bitblt(regs.gpr[10],(int32_t)regs.gpr[2],
                        (int32_t)regs.gpr[8],(int32_t)regs.gpr[9],(int32_t)stack_argument(40),
                        stack_argument(48),(int32_t)stack_argument(56),(int32_t)stack_argument(64),
                        (uint32_t)stack_argument(72),(uint32_t)stack_argument(80),(uint32_t)stack_argument(88));
                return 0;
            }
            if (wine_gdi_memory.table && regs.rip == wine_win32u_pc[WINE_GDI_ALPHA_BLEND] &&
                (uint32_t)regs.gpr[0] == WINE_GDI_ALPHA_BLEND_SERVICE) {
                regs.gpr[0]=0;
                if (wine_gdi_memory_owned() && regs.gpr[4]<VA_LIMIT &&
                    guest_can_access(regs.gpr[4]+40,64,READ))
                    regs.gpr[0]=wine_gdi_alpha_blend(regs.gpr[10],(int32_t)regs.gpr[2],
                        (int32_t)regs.gpr[8],(int32_t)regs.gpr[9],(int32_t)stack_argument(40),
                        stack_argument(48),(int32_t)stack_argument(56),(int32_t)stack_argument(64),
                        (int32_t)stack_argument(72),(int32_t)stack_argument(80),
                        (uint32_t)stack_argument(88),stack_argument(96));
                return 0;
            }
            if ((regs.rip == wine_win32u_pc[WINE_GET_PROP] && (uint32_t)regs.gpr[0]==WINE_GET_PROP_SERVICE) ||
                (regs.rip == wine_win32u_pc[WINE_SET_PROP] && (uint32_t)regs.gpr[0]==WINE_SET_PROP_SERVICE) ||
                (regs.rip == wine_win32u_pc[WINE_REMOVE_PROP] && (uint32_t)regs.gpr[0]==WINE_REMOVE_PROP_SERVICE)) {
                const unsigned syscall=regs.gpr[0];
                const unsigned op=syscall==WINE_SET_PROP_SERVICE ? WINDOW_PROPERTY_SET :
                    syscall==WINE_GET_PROP_SERVICE ? WINDOW_PROPERTY_GET : WINDOW_PROPERTY_REMOVE;
                regs.gpr[0]=guest_window_property(regs.gpr[10],regs.gpr[2],regs.gpr[8],op);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_CALL_TWO_PARAM] &&
                (uint32_t)regs.gpr[0]==WINE_CALL_TWO_PARAM_SERVICE) {
                const unsigned selector=regs.gpr[8];
                if (selector==WINE_MONITOR_FROM_RECT_SELECTOR || selector==WINE_GET_MONITOR_INFO_SELECTOR) {
                    regs.gpr[0]=guest_monitor(regs.gpr[10],regs.gpr[2],
                        selector==WINE_MONITOR_FROM_RECT_SELECTOR ? GUEST_MONITOR_FROM_RECT : GUEST_MONITOR_GET_INFO);
                    return 0;
                }
            }
            if (regs.rip == wine_win32u_pc[WINE_GET_GUI_THREAD_INFO] &&
                (uint32_t)regs.gpr[0]==WINE_GET_GUI_THREAD_INFO_SERVICE) {
                regs.gpr[0]=query_gui_thread_info(regs.gpr[10],regs.gpr[2]);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_CALL_NO_PARAM] &&
                (uint32_t)regs.gpr[0]==WINE_CALL_NO_PARAM_SERVICE &&
                (uint32_t)regs.gpr[10]==WINE_GET_DESKTOP_WINDOW_SELECTOR) {
                regs.gpr[0]=window_query(0,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_DESKTOP);
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_GET_WINDOW_ANCESTOR] &&
                (uint32_t)regs.gpr[0]==WINE_GET_WINDOW_ANCESTOR_SERVICE) {
                const unsigned type=regs.gpr[2];
                regs.gpr[0]=type>=1 && type<=3 ? window_query(regs.gpr[10],GUI_QUERY_WINDOW_RELATION,
                    WINDOW_QUERY_ANCESTOR_PARENT+type-1) : 0;
                return 0;
            }
            if (regs.rip == wine_win32u_pc[WINE_MESSAGE_CALL] &&
                (uint32_t)regs.gpr[0]==WINE_MESSAGE_CALL_SERVICE &&
                regs.gpr[4]<=UINT64_MAX-64 && guest_can_access(regs.gpr[4]+48,16,READ) &&
                (uint32_t)stack_argument(48)==WINE_MESSAGE_DEF_WINDOW_PROC &&
                !(uint32_t)stack_argument(56)) {
                const unsigned msg=regs.gpr[2];
                if (msg>=0x000c && msg<=0x000e) {
                    regs.gpr[0]=wine_default_caption_message(regs.gpr[10],msg,regs.gpr[8],regs.gpr[9]);
                    return 0;
                }
            }
            if (regs.rip == native_syscall_pc[NATIVE_QUERY_SYSTEM_EX]) {
                regs.gpr[0]=query_guest_system_information_ex(regs.gpr[10],regs.gpr[2],regs.gpr[8],
                                                             regs.gpr[9],stack_argument(40),stack_argument(48));
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_QUERY_PROCESS]) {
                query_process_information();
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_INIT_NLS]) {
                init_nls_files();
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_NLS_SECTION]) {
                get_nls_section();
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_QUERY_TOKEN]) {
                regs.gpr[0]=query_guest_token(regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_TRACE_EVENT]) {
                /* No ETW session exists in this guest. Do not send event
                 * buffers to a host logger or report that they were logged. */
                regs.gpr[0]=0xc00000bb;
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_QUERY_WNF]) {
                regs.gpr[0]=query_guest_wnf_state(regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                                 stack_argument(40),stack_argument(48));
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_QUERY_WNF_NAME] ||
                regs.rip == native_syscall_pc[NATIVE_UPDATE_WNF]) {
                /* The guest models selected read views. General WNF
                 * state metadata and publishing are unavailable. */
                regs.gpr[0] = 0xc00000bb;
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_OPEN_PROCESS_TOKEN]) {
                regs.gpr[0]=open_guest_query_token(regs.gpr[10],regs.gpr[2],regs.gpr[8]);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_QUERY_LICENSE]) {
                /* Execute does not supply Windows product policy or entitlements.
                 * Expose neither host licenses nor an emulated grant. */
                regs.gpr[0]=0xc00000bb;
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_OPEN_KEY]) {
                regs.gpr[0]=open_registry_key(regs.gpr[10],regs.gpr[2],regs.gpr[8],0,0);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_OPEN_KEY_EX]) {
                if ((uint32_t)regs.gpr[9]) regs.gpr[0]=0xc00000bb;
                else regs.gpr[0]=open_registry_key(regs.gpr[10],regs.gpr[2],regs.gpr[8],0,0);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_QUERY_PERF_COUNTER]) {
                regs.gpr[0]=regs.gpr[10] ? query_performance_counter(regs.gpr[10],regs.gpr[2]) : 0xc0000005;
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_SET_PROCESS]) {
                /* The guest does not register with the host's fault reporting.
                 * As for other unsupported settings, reject the information class
                 * rather than claiming that process settings were changed. */
                regs.gpr[0]=regs.gpr[10]==UINT64_MAX ? 0xc0000003 : 0xc0000008;
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_QUERY_VIRTUAL_MEMORY]) {
                regs.gpr[0]=query_guest_virtual_memory(regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                                       stack_argument(40),stack_argument(48));
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_VIRTUAL_PROTECT]) {
                regs.gpr[0]=nt_memory_call(VM_PROTECT,regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                           stack_argument(40),0);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_QUERY_VALUE_KEY]) {
                regs.gpr[0]=query_registry_value(regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                                stack_argument(40),stack_argument(48));
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_ENUM_KEY]) {
                regs.gpr[0]=query_registry_data(3,regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                               stack_argument(40),stack_argument(48));
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_QUERY_SYSTEM]) {
                regs.gpr[0]=query_guest_system_information(regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_SET_VALUE_KEY]) { set_registry_value(regs.gpr[10]); return 0; }
            if (regs.rip == native_syscall_pc[NATIVE_CLOSE]) {
                regs.gpr[0]=native_close_handle(regs.gpr[10]);
                check_invalid_close(regs.gpr[0]);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_CREATE_EVENT]) {
                regs.gpr[0]=native_create_event(regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_SET_EVENT] ||
                regs.rip == native_syscall_pc[NATIVE_RESET_EVENT] ||
                regs.rip == native_syscall_pc[NATIVE_CLEAR_EVENT]) {
                regs.gpr[0]=native_change_event(regs.gpr[10],
                    regs.rip == native_syscall_pc[NATIVE_CLEAR_EVENT] ? 0 : regs.gpr[2],
                    regs.rip == native_syscall_pc[NATIVE_SET_EVENT]);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_WAIT_SINGLE]) {
                regs.gpr[0]=native_wait_single(regs.gpr[10],regs.gpr[2],regs.gpr[8]);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_QUERY_THREAD]) {
                regs.gpr[0]=query_thread_information(regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_QUERY_OBJECT]) {
                regs.gpr[0]=query_guest_object(regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_DUP_OBJECT]) {
                regs.gpr[0]=duplicate_guest_object(regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                                   stack_argument(40),stack_argument(48),stack_argument(56));
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_CREATE_MUTANT]) {
                regs.gpr[0]=native_sync_object(0,regs.gpr[10],regs.gpr[2],regs.gpr[8],!!(uint8_t)regs.gpr[9],0);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_CREATE_SEMAPHORE]) {
                regs.gpr[0]=native_sync_object(2,regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_RELEASE_SEMAPHORE]) {
                regs.gpr[0]=native_release_sync(regs.gpr[10],regs.gpr[2],regs.gpr[8],RPC_RELEASE_SEMAPHORE);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_OPEN_SEMAPHORE]) {
                regs.gpr[0]=native_sync_object(1,regs.gpr[10],regs.gpr[2],regs.gpr[8],0,0);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_RELEASE_MUTANT]) {
                regs.gpr[0]=native_release_sync(regs.gpr[10],0,regs.gpr[2],RPC_RELEASE_MUTANT);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_OPEN_DIRECTORY]) {
                regs.gpr[0]=native_open_base_directory(regs.gpr[10],regs.gpr[2],regs.gpr[8]);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_CREATE_SECTION]) {
                regs.gpr[0]=create_guest_section(regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                                 stack_argument(40),stack_argument(48),stack_argument(56));
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_OPEN_SECTION]) {
                regs.gpr[0]=open_guest_section(regs.gpr[10],regs.gpr[2],regs.gpr[8]);
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_MAP_SECTION]) {
                regs.gpr[0]=map_guest_section(regs.gpr[10],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                    stack_argument(40),stack_argument(48),stack_argument(56),stack_argument(64),
                    stack_argument(72),stack_argument(80));
                return 0;
            }
            if (regs.rip == native_syscall_pc[NATIVE_UNMAP_SECTION] ||
                regs.rip == native_syscall_pc[NATIVE_UNMAP_SECTION_EX]) {
                regs.gpr[0]=unmap_guest_section(regs.gpr[10],regs.gpr[2],
                    regs.rip==native_syscall_pc[NATIVE_UNMAP_SECTION_EX] ? regs.gpr[8] : 0);
                return 0;
            }
        }
        if (event == CPU_BUDGET) {
            yield_cpu();
            return 0;
        }
    }

    if (event != CPU_BREAKPOINT) return -(int)event;
    if (!regs.is_compat && breakpoint_opcode==0xcc && software_raise_ntdll_base &&
        regs.rip==software_raise_ntdll_base+EXECUTE_UNHANDLED_MEMORY_FAULT_RVA)
        unhandled_memory_fault();
    if (regs.is_compat && breakpoint_opcode==0xcc && active->wow_leaf_gate) {
        const uint64_t cleanup=regs.rip-1-active->wow_leaf_gate;
        if (cleanup<=20 && !(cleanup&3)) return wow64_leaf_call((unsigned)cleanup);
    }
    slot = regs.rip - 1 - gates;
    if (slot == 0) {
        active->return_value = (uint32_t)regs.gpr[0];
        return 2;
    }
    if (slot < 2 || slot % 2 || slot > 2*IMPORT_COUNT) {
        if (breakpoint_opcode!=0xcc || regs.is_compat || !allow_breakpoint_dispatch || active->software_dispatching)
            return -CPU_BREAKPOINT;
        dispatch_guest_exception(0x80000003u,regs.rip-1);
        return 0;
    }
dispatch_service:;
    const char *str = (const char *)(uintptr_t)regs.gpr[1];
    unsigned service = (slot-2)/2;
    const int resume_leaf = (flags & BATCH_LEAVES) && event == CPU_BREAKPOINT && active->builtin_leaf_calls != leaves;
#ifdef EXECUTE_PULMU_CPU
    /* Only yield at an outer gate, before entering Wine. No callbacks,
     * pinned output buffers or native stacks may span a worker change.
     * Leave standard handle normalization and alertable waits to Wine. */
    if ((flags & YIELD_WORKER_WAITS) && !regs.is_compat) {
        if (service==GUI_REQUEST && (uint32_t)regs.gpr[2]==GUI_WAIT_PAIR && regs.gpr[9])
            return STEP_WAIT_PAIR;
        /* STD_ERROR_HANDLE (-12) starts the range of standard and
         * special handles. Polls cannot release an idle worker. */
        if ((service==WAIT_SINGLE || (service==WAIT_SINGLE_EX && !regs.gpr[8])) &&
            regs.gpr[1]<(uint32_t)-12 && (uint32_t)regs.gpr[2])
            return STEP_WAIT_SINGLE;
    }
#endif
    /* A service can call guest code which dispatches more services.
     * Charge only the outer invocation and exclude reentrant CPU time. */
    const int trace_service = active->trace_pulmu && !active->service_depth++;
    const double service_start = trace_service ? pulmu_clock() - active->cpu_ms : 0;
    if (wow64_leaf[service]) {
        regs.gpr[0]=wine_leaf(service,regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
    } else switch (service) {
    case DISPLAY_CLASS:
    case DISPLAY_CLASS_ANSI: regs.gpr[0]=register_class(regs.gpr[1],regs.gpr[2],service==DISPLAY_CLASS_ANSI); break;
    case WOW64_MODULE:
        regs.gpr[0]=wow64_module(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
        break;
    case INIT_WOW_TEB:
#ifdef EXECUTE_PULMU_CPU
        pulmu_prepare_low_pages();
#endif
        active->wow_leaf_gate=(uint32_t)regs.gpr[2];
        active->wow_context=(uint32_t)regs.gpr[8];
        regs.tls_base[0] = regs.gpr[1];
        regs.tls_limit[0] = 0xfffff;
        regs.tls_flags[0] = 0x80000051;
        cpu_load_segment(&regs,4,0x63);
        break;
    case SURFACE_OPEN32:
    case SURFACE_OPEN: {
        unsigned error=0;
        regs.gpr[0]=surface_open(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40),
            (slot-2)/2 == SURFACE_OPEN32 ? 4 : 8,stack_argument(48),stack_argument(56),stack_argument(64),
            stack_argument(72),stack_argument(80),&error);
        if (error) set_last_error(error);
        break;
    }
    case GUI_REQUEST:
        if ((uint32_t)regs.gpr[2]==GUI_PROCESS_MITIGATION)
            regs.gpr[0]=process_mitigation(regs.gpr[1],regs.gpr[8],regs.gpr[9]);
        else if ((uint32_t)regs.gpr[2]==GUI_PROCESS_MEMORY)
            regs.gpr[0]=child_memory_transfer(regs.gpr[1],regs.gpr[8],regs.gpr[9]);
        else if ((uint32_t)regs.gpr[2]==GUI_TOKEN_LABEL)
            regs.gpr[0]=guest_token_label(regs.gpr[1],regs.gpr[8],regs.gpr[9]);
        else if ((uint32_t)regs.gpr[2]==GUI_THREAD_HANDLE && (regs.gpr[1]&~GUEST_SECTION_MASK)==GUEST_SECTION_TAG)
            regs.gpr[0]=guest_section_flags(regs.gpr[1],regs.gpr[8],regs.gpr[9]);
        else if ((uint32_t)regs.gpr[2]==EXECUTE_FONT_DESIGN)
            regs.gpr[0]=regs.gpr[8]==1 ? font_glyphs(regs.gpr[9]) : font_design(regs.gpr[9]);
        else if ((uint32_t)regs.gpr[2]==EXECUTE_BULK_REQUEST)
            regs.gpr[0]=bulk_memory(regs.gpr[8],regs.gpr[9]);
        else if ((uint32_t)regs.gpr[2]==EXECUTE_RASTER_REQUEST)
            regs.gpr[0]=raster_request(regs.gpr[8],regs.gpr[9]);
        else if ((uint32_t)regs.gpr[2]==GUI_VIRTUAL_QUERY)
            regs.gpr[0]=query_virtual_memory_basic(regs.gpr[1],regs.gpr[9],(uint32_t)regs.gpr[8]);
        else if ((uint32_t)regs.gpr[2]==GUI_UPDOWN_FIXTURE_SEND)
            regs.gpr[0]=prepare_updown_fixture_send(regs.gpr[1],regs.gpr[8],regs.gpr[9]);
        else regs.gpr[0]=(uint32_t)regs.gpr[2]==GUI_WINDOW_PROCEDURE ? 0 :
            gui_request(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
        if ((uint32_t)regs.gpr[2]==GUI_WAIT_MESSAGE_OBJECTS)
            regs.gpr[0]=dispatch_wait_apcs(regs.gpr[0]);
        break;
    case WINDOW_STYLE_LONG: {
        const unsigned action=regs.gpr[9];
        if ((int32_t)regs.gpr[2]==-4 && (action==WINDOW_LONG_READ_PROC_W ||
            action==WINDOW_LONG_SWAP_PROC_W || action==WINDOW_LONG_SEND_NOTIFY_PROC_W))
            regs.gpr[0]=window_procedure_long(regs.gpr[1],regs.gpr[8],
                action==WINDOW_LONG_SWAP_PROC_W ? WINDOW_PROCEDURE_SWAP : WINDOW_PROCEDURE_GET,
                action==WINDOW_LONG_SEND_NOTIFY_PROC_W);
        else if ((int32_t)regs.gpr[2]==-24 && (action==WINDOW_LONG_CLASS_PROC_W || action==WINDOW_LONG_CLASS_PROC_A))
            regs.gpr[0]=window_procedure_long(regs.gpr[1],regs.gpr[8],
                action==WINDOW_LONG_CLASS_PROC_W ? WINDOW_PROCEDURE_CLASS_W : WINDOW_PROCEDURE_CLASS_A,0);
        else regs.gpr[0]=window_style_long(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
        break;
    }
    case WINDOW_QUERY: regs.gpr[0]=window_query(regs.gpr[1],regs.gpr[2],regs.gpr[8]); break;
    case QUERY_GUI_THREAD_INFO: regs.gpr[0]=query_gui_thread_info(regs.gpr[1],regs.gpr[2]); break;
    case READ_GUEST_KEYBOARD_STATE: regs.gpr[0]=read_guest_keyboard_state(regs.gpr[1]); break;
    case READ_GUEST_KEY_STATE: regs.gpr[0]=read_guest_key_state(regs.gpr[1]); break;
    case CHANGE_GUEST_FOCUS: regs.gpr[0]=change_guest_focus(regs.gpr[1]); break;
    case BUILD_GUEST_HWND_SIBLINGS:
        regs.gpr[0]=build_guest_hwnd_list(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],WINDOW_QUERY_CONTROL_SIBLINGS);
        break;
    case BUILD_GUEST_HWND_LIST:
        regs.gpr[0]=build_guest_hwnd_list(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
        break;
    case WINDOW_GEOMETRY: regs.gpr[0]=window_geometry(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]); break;
    case REGISTER_USER_ATOM: regs.gpr[0]=register_clipboard_format(regs.gpr[1]); break;
    case GET_USER_FORMAT_NAME: regs.gpr[0]=get_clipboard_format_name(regs.gpr[1],regs.gpr[2],regs.gpr[8]); break;
    case READ_DPI: regs.gpr[0]=read_dpi(regs.gpr[1],regs.gpr[2]); break;
    case GUEST_WINDOW_PROPERTY: regs.gpr[0]=guest_window_property(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]); break;
    case GUEST_MONITOR: regs.gpr[0]=guest_monitor(regs.gpr[1],regs.gpr[2],regs.gpr[8]); break;
    case READ_WINDOW_CAPTION: regs.gpr[0]=read_window_caption(regs.gpr[1],regs.gpr[2],regs.gpr[8]); break;
    case WRITE_WINDOW_CAPTION: regs.gpr[0]=write_window_caption(regs.gpr[1],regs.gpr[2]); break;
    case GET_USER_CLASS_NAME: regs.gpr[0]=get_class_name(regs.gpr[1],regs.gpr[2],regs.gpr[8]); break;
    case COMPOSITION_COMMIT: regs.gpr[0]=composition_commit(regs.gpr[1],regs.gpr[2],NULL); break;
    case SURFACE_PRESENT: surface_present(regs.gpr[1],regs.gpr[2],regs.gpr[8]); break;
    case ENTER_CS: regs.gpr[0] = enter_cs(regs.gpr[1]); break;
    case GUEST_INITIALIZE_CS_EX:
        regs.gpr[0]=initialize_guest_critical_section_ex(regs.gpr[1],(unsigned)regs.gpr[2],(unsigned)regs.gpr[8]);
        break;
    case LEAVE_CS: regs.gpr[0] = leave_cs(regs.gpr[1]); break;
    case CREATE_THREAD:
        regs.gpr[0] = create_thread(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40),stack_argument(48));
        break;
    case CREATE_SELF_THREAD:
    case CREATE_SELF_THREAD_EX:
        /* Libraries may use the extended API for their own workers. Only
         * the current guest's pseudo handle is valid, as for NtCreateThreadEx. */
        if (regs.gpr[1]!=UINTPTR_MAX) {
            set_last_error(6);
            regs.gpr[0]=0;
            break;
        }
        regs.gpr[0]=create_self_thread(UINTPTR_MAX,regs.gpr[2],regs.gpr[8],regs.gpr[9],
            stack_argument(40),stack_argument(48),service==CREATE_SELF_THREAD_EX ? stack_argument(56) : 0,
            stack_argument(service==CREATE_SELF_THREAD_EX ? 64 : 56));
        break;
    case GET_THREAD_CODE: regs.gpr[0] = get_thread_code(regs.gpr[1],regs.gpr[2]); break;
    case EXIT_THREAD:
        if (active->trace_pulmu) --active->service_depth;
        active->return_value = (uint32_t)regs.gpr[1];
        return 3;
    case CREATE_PROCESS:
        regs.gpr[0] = create_process(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40),
            stack_argument(48),stack_argument(56),stack_argument(64),stack_argument(72),stack_argument(80));
        break;
    case CREATE_PROCESS_AS_USER:
        regs.gpr[0] = create_process_as_user(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
            stack_argument(40),stack_argument(48),stack_argument(56),stack_argument(64),
            stack_argument(72),stack_argument(80),stack_argument(88));
        break;
    case RESUME_THREAD: regs.gpr[0] = resume_thread(regs.gpr[1]); break;
    case SUSPEND_THREAD: regs.gpr[0] = suspend_thread(regs.gpr[1]); break;
    case WAIT_SINGLE: regs.gpr[0] = wait_single(regs.gpr[1],regs.gpr[2]); break;
    case WAIT_SINGLE_EX:
        regs.gpr[0]=dispatch_wait_apcs(wait_single_ex(regs.gpr[1],regs.gpr[2],!!regs.gpr[8]));
        break;
    case NT_QUEUE_USER_APC:
        if (regs.gpr[1]>UINT32_MAX && regs.gpr[1]!=UINT64_MAX-1) regs.gpr[0]=0xc0000008;
        else if (!regs.gpr[2]) regs.gpr[0]=0xc000000d;
        else regs.gpr[0]=user_apc(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40),NULL);
        break;
    case GET_EXIT_CODE: regs.gpr[0] = get_process_code(regs.gpr[1],regs.gpr[2]); break;
    case OPEN_FILE_A:
    case OPEN_FILE_W: {
        unsigned mode=stack_argument(40), flags=stack_argument(48), last=0;
        /* The upper word carries the NT mode reported by NtQueryInformationFile. */
        if (flags&0x40000000u) mode|=512; /* FILE_FLAG_OVERLAPPED */
        else mode|=0x20u<<16;
        if (flags&0x80000000u) mode|=2u<<16; /* FILE_FLAG_WRITE_THROUGH */
        if (flags&0x08000000u) mode|=4u<<16; /* FILE_FLAG_SEQUENTIAL_SCAN */
        if (flags&0x20000000u) mode|=8u<<16; /* FILE_FLAG_NO_BUFFERING */
        if (flags&0x04000000u) mode|=0x1000u<<16; /* FILE_FLAG_DELETE_ON_CLOSE */
        if (flags&0x02000000u) mode|=1024; /* FILE_FLAG_BACKUP_SEMANTICS */
        if (regs.gpr[9]) {
            /* Win64 SECURITY_ATTRIBUTES.bInheritHandle. Only expose grants
             * already available within this guest process group. */
            uint32_t inherit;
            if (!guest_can_access(regs.gpr[9],20,READ)) {
                set_error(87);
                regs.gpr[0]=UINT64_MAX;
                break;
            }
            guest_read(&inherit,regs.gpr[9]+16,4);
            if (inherit) mode|=2048;
        }
        /* Win32 CreateFile adds SYNCHRONIZE and FILE_READ_ATTRIBUTES to
         * the requested access before it issues the NT open. */
        unsigned access=(unsigned)regs.gpr[2]|0x100080;
        int result=regs.gpr[1] ? file_open(regs.gpr[1],(slot-2)/2==OPEN_FILE_W,access,regs.gpr[8],mode,&last) : -87;
        if (result<0 || (mode&255)==2 || (mode&255)==4) set_error(result<0 ? (unsigned)-result : last);
        regs.gpr[0] = result<0 ? UINT64_MAX : (unsigned)result;
        break;
    }
    case WRITE_FILE:
    case READ_FILE:
        regs.gpr[0]=transfer_file(service,regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40),8);
        break;
    case CLOSE_HANDLE:
        if (guest_file_or_console(regs.gpr[1])) {
            int error=file_close(regs.gpr[1]);
            if(error) set_error(error);
            regs.gpr[0]=!error;
        } else if ((regs.gpr[1] & ~GUEST_SECTION_MASK) == GUEST_SECTION_TAG) {
            unsigned status=close_guest_section(regs.gpr[1]);
            if (status) set_error(wine_error(status));
            regs.gpr[0]=!status;
        } else if ((regs.gpr[1] & ~GUEST_TOKEN_MASK) == GUEST_TOKEN_TAG) {
            unsigned status=close_guest_query_token(regs.gpr[1]);
            if (status) set_error(wine_error(status));
            regs.gpr[0]=!status;
        } else regs.gpr[0] = close_handle(regs.gpr[1]);
        if (!regs.gpr[0] && last_error()==6) check_invalid_close(0xc0000008);
        break;
    case REG_OPEN: regs.gpr[0]=registry_open(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40),0,0); break;
    case NT_SUSPEND_PROCESS:
    case NT_RESUME_PROCESS: {
        unsigned values[4]={0};
        const unsigned op=service==NT_SUSPEND_PROCESS ? RPC_PROCESS_SUSPEND : RPC_PROCESS_RESUME;
        regs.gpr[0]=process_request(op,regs.gpr[1],0,NULL,NULL,values);
        break;
    }
    case NT_OPEN_THREAD:
    case NT_OPEN_PROCESS:
        regs.gpr[0]=open_guest_client(service==NT_OPEN_THREAD,regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
        break;
    case NT_OPEN_PROCESS_TOKEN_EX:
        regs.gpr[0]=(unsigned)regs.gpr[8] ? 0xc00000bb : open_guest_query_token(regs.gpr[1],regs.gpr[2],regs.gpr[9]);
        break;
    case NT_OPEN_QUERY_TOKEN:
        regs.gpr[0]=open_guest_query_token(regs.gpr[1],regs.gpr[2],regs.gpr[8]);
        break;
    case NT_CHECK_SANDBOXED_TOKEN:
        regs.gpr[0]=check_guest_sandboxed_token(regs.gpr[1],regs.gpr[2]);
        break;
    case NT_QUERY_TOKEN:
        regs.gpr[0]=query_guest_token(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
        break;
    case REG_CREATE: {
        uint64_t out=stack_argument(64), disposition=stack_argument(72);
        if (!out) regs.gpr[0]=1010; /* ERROR_BADKEY */
        else if ((unsigned)regs.gpr[8]) regs.gpr[0]=87; /* reserved */
        else if (regs.gpr[9] || (unsigned)stack_argument(40) || stack_argument(56)) regs.gpr[0]=50;
        else if (!guest_can_access(out,8,WRITE) || (disposition && !guest_can_access(disposition,4,WRITE)))
            regs.gpr[0]=998;
        else regs.gpr[0]=registry_open(regs.gpr[1],regs.gpr[2],0,stack_argument(48),out,1,disposition);
        break;
    }
    case REG_QUERY:
        regs.gpr[0]=regs.gpr[8] ? 87 : registry_query(regs.gpr[1],regs.gpr[2],0,regs.gpr[9],
                                                     stack_argument(40),stack_argument(48));
        break;
    case REG_QUERY_PATH:
        regs.gpr[0]=registry_query(regs.gpr[1],regs.gpr[8],regs.gpr[2],regs.gpr[9],
                                   stack_argument(40),stack_argument(48));
        break;
    case NT_OPEN_REG_KEY: case NT_OPEN_REG_KEY_EX:
        regs.gpr[0]=service==NT_OPEN_REG_KEY_EX && (unsigned)regs.gpr[9] ? 0xc00000bb :
            open_registry_key(regs.gpr[1],regs.gpr[2],regs.gpr[8],0,0);
        break;
    case NT_CREATE_REG_KEY:
        /* The provider supports nonvolatile keys without a class. */
        regs.gpr[0]=stack_argument(40) || (unsigned)stack_argument(48) ? 0xc00000bb :
            open_registry_key(regs.gpr[1],regs.gpr[2],regs.gpr[8],1,stack_argument(56));
        break;
    case NT_SET_REG_VALUE:
        set_registry_value(regs.gpr[1]);
        break;
    case NT_QUERY_REG_VALUE:
        regs.gpr[0]=query_registry_value(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                        stack_argument(40),stack_argument(48));
        break;
    case NT_ENUM_REG_VALUE:
        regs.gpr[0]=query_registry_data(0,regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                      stack_argument(40),stack_argument(48));
        break;
    case NT_ENUM_REG_KEY:
        regs.gpr[0]=query_registry_data(3,regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                      stack_argument(40),stack_argument(48));
        break;
    case NT_QUERY_REG_KEY:
        regs.gpr[0]=query_registry_data(1,regs.gpr[1],0,regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
        break;
    case NT_DELETE_REG_KEY:
        regs.gpr[0]=registry_extended(2,regs.gpr[1],0,0,0,0,0);
        break;
    case NT_DELETE_REG_VALUE: {
        struct native_unicode_arg name;
        uint64_t handle=regs.gpr[1];
        if (is_registry_handle(handle)) handle &= GUEST_REGISTRY_ID_MASK;
        if (handle>UINT32_MAX) regs.gpr[0]=0xc0000008; /* STATUS_INVALID_HANDLE */
        else if (!read_native_unicode(regs.gpr[2],&name)) regs.gpr[0]=0xc0000005;
        else regs.gpr[0]=registry_extended(4,handle,0,0,name.address,name.length/2,0);
        break;
    }
    case RTL_SET_HEAP_INFO:
        if (!(unsigned)regs.gpr[2] && regs.gpr[9]>=4 && !guest_can_access(regs.gpr[8],4,READ))
            regs.gpr[0]=0xc0000005; /* STATUS_ACCESS_VIOLATION */
        else regs.gpr[0]=set_guest_heap_information(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
        break;
    case REG_CLOSE: regs.gpr[0]=registry_close(regs.gpr[1]); break;
    case REG_WRITE: {
        uint64_t data=stack_argument(40);
        unsigned size=stack_argument(48);
        regs.gpr[0]=size>65536 ? 223 : size && !guest_can_access(data,size,READ) ? 87 :
            registry_write(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],data,size);
        break;
    }
    case GET_ENVIRONMENT_VARIABLE_W:
        regs.gpr[0]=get_environment_variable_w(regs.gpr[1],regs.gpr[2],regs.gpr[8]);
        break;
    case GUEST_SET_ENVIRONMENT_W:
        regs.gpr[0]=set_environment_variable_w(regs.gpr[1],regs.gpr[2]);
        break;
    case EXPAND_ENVIRONMENT_STRINGS_W:
        regs.gpr[0]=expand_environment_strings_w(regs.gpr[1],regs.gpr[2],regs.gpr[8]);
        break;
    case GET_ENVIRONMENT_STRINGS_W: regs.gpr[0]=get_environment_strings_w(); break;
    case SET_ENVIRONMENT_STRINGS_W: regs.gpr[0]=set_environment_strings_w(regs.gpr[1]); break;
    case FREE_ENVIRONMENT_STRINGS_W: regs.gpr[0]=free_environment_strings_w(regs.gpr[1]); break;
    case CPUTS: regs.gpr[0] = (uint32_t)wine_cputs(str); break;
    case STRCHR: regs.gpr[0] = (uintptr_t)wine_strchr(str, (int)regs.gpr[2]); break;
    case TLS_ALLOC: regs.gpr[0]=mapped_tls_alloc(); break;
    case TLS_FREE: regs.gpr[0]=!mapped_tls_free(regs.gpr[1]); break;
    case TLS_GET: regs.gpr[0]=mapped_tls_get(regs.gpr[1]); break;
    case TLS_SET: regs.gpr[0]=!mapped_tls_set(regs.gpr[1],regs.gpr[2]); break;
    case NT_TLS_ALLOC: {
        uintptr_t out=regs.gpr[1];
        if (!guest_can_access(out,4,WRITE)) {regs.gpr[0]=0xc0000005; break;}
        unsigned index=mapped_tls_alloc();
        regs.gpr[0]=index==UINT32_MAX ? 0xc0000017 : 0;
        if (!regs.gpr[0]) guest_write(out,&index,4);
        break;
    }
    case NT_TLS_FREE: regs.gpr[0]=mapped_tls_free(regs.gpr[1]); break;
    case NT_TLS_SET: regs.gpr[0]=mapped_tls_set(regs.gpr[1],regs.gpr[2]); break;
    case MODULE_HANDLE_A: regs.gpr[0]=mapped_module_handle_a(regs.gpr[1]); break;
    case MODULE_HANDLE_W: regs.gpr[0]=mapped_module_handle_w(regs.gpr[1]); break;
    case MODULE_FILENAME_W: {
        unsigned chars=(uint32_t)regs.gpr[8];
        if (chars>32767) chars=32767;
        if (chars && !guest_can_access(regs.gpr[2],(size_t)chars*2,WRITE)) {
            set_last_error(998); /* ERROR_NOACCESS */
            regs.gpr[0]=0;
        } else regs.gpr[0]=mapped_module_filename(regs.gpr[1],regs.gpr[2],chars);
        break;
    }
    case RTL_MB_TO_WIDE:
        regs.gpr[0]=rtl_mb_to_wide(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
        break;
    case RTL_MB_TO_WIDE_SIZE:
        regs.gpr[0]=rtl_mb_to_wide_size(regs.gpr[1],regs.gpr[2],regs.gpr[8]);
        break;
    case RTL_WIDE_TO_MB:
        regs.gpr[0]=rtl_wide_to_mb(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
        break;
    case RTL_WIDE_TO_MB_SIZE:
        regs.gpr[0]=rtl_wide_to_mb_size(regs.gpr[1],regs.gpr[2],regs.gpr[8]);
        break;
    case RTL_VSNPRINTF:
        regs.gpr[0]=(uint32_t)guest_vsnprintf(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
        break;
    case RTL_VSNWPRINTF:
        regs.gpr[0]=(uint32_t)guest_vsnwprintf(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
        break;
    case GET_PEB: regs.gpr[0] = current_peb(); break;
    case ACTCTX_FIND_STRING: regs.gpr[0]=actctx_find_string(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40)); break;
    case ACTCTX_FIND_GUID: regs.gpr[0]=actctx_find_guid(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40)); break;
    case ACTCTX_QUERY: regs.gpr[0]=actctx_query(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40),stack_argument(48),stack_argument(56)); break;
    case ACTCTX_QUERY_ACTIVE: regs.gpr[0]=actctx_query_active(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]); break;
    case ACTCTX_QUERY_SETTINGS: regs.gpr[0]=actctx_query_settings(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40),stack_argument(48),stack_argument(56)); break;
    case ACTCTX_CREATE: regs.gpr[0]=actctx_create(regs.gpr[1],regs.gpr[2]); break;
    case ACTCTX_GET_ACTIVE: regs.gpr[0]=actctx_get_active(regs.gpr[1]); break;
    case ACTCTX_ACTIVATE: regs.gpr[0]=actctx_activate(regs.gpr[1],regs.gpr[2],regs.gpr[8]); break;
    case ACTCTX_DEACTIVATE:
        /* Windows treats a zero cookie as an empty scope, even if another
         * frame is active. Only real cookies participate in Wine's lookup. */
        if (regs.gpr[2]) actctx_deactivate(regs.gpr[1],regs.gpr[2]);
        break;
    case ACTCTX_RELEASE: actctx_release(regs.gpr[1]); break;
    case RTL_IMAGE_HEADER: regs.gpr[0]=rtl_image_header(regs.gpr[1]); break;
    case RTL_IMAGE_DIRECTORY: regs.gpr[0]=rtl_image_directory(regs.gpr[1],(uint32_t)regs.gpr[2],(uint16_t)regs.gpr[8],regs.gpr[9]); break;
    case RTL_IMAGE_SECTION: regs.gpr[0]=rtl_image_section(regs.gpr[1],regs.gpr[2],(uint32_t)regs.gpr[8]); break;
    case RTL_IMAGE_RVA: regs.gpr[0]=rtl_image_rva(regs.gpr[1],regs.gpr[2],(uint32_t)regs.gpr[8],regs.gpr[9]); break;
    case RTL_FIND_DIRECT_EXPORT: regs.gpr[0]=rtl_find_direct_export(regs.gpr[1],regs.gpr[2]); break;
    case RTL_INIT_ANSI: rtl_init_ansi(regs.gpr[1],regs.gpr[2]); break;
    case RTL_INIT_ANSI_EX: regs.gpr[0]=rtl_init_ansi_ex(regs.gpr[1],regs.gpr[2]); break;
    case RTL_INIT_UNICODE: rtl_init_unicode(regs.gpr[1],regs.gpr[2]); break;
    case RTL_INIT_UNICODE_EX: regs.gpr[0]=rtl_init_unicode_ex(regs.gpr[1],regs.gpr[2]); break;
    case RTL_FREE_ANSI: rtl_free_ansi(regs.gpr[1]); break;
    case RTL_FREE_UNICODE: rtl_free_unicode(regs.gpr[1]); break;
    case RTL_ANSI_TO_UNICODE: regs.gpr[0]=rtl_ansi_to_unicode(regs.gpr[1],regs.gpr[2],(uint8_t)regs.gpr[8]); break;
    case RTL_UNICODE_TO_ANSI: regs.gpr[0]=rtl_unicode_to_ansi(regs.gpr[1],regs.gpr[2],(uint8_t)regs.gpr[8]); break;
    case RTL_CREATE_UNICODE: regs.gpr[0]=rtl_create_unicode(regs.gpr[1],regs.gpr[2]); break;
#define RTL_GATE_VOID(name, types, args) case RTL_GUEST_##name: rtl_guest_##name args; break;
#define RTL_GATE_RETURN(type, name, types, args) case RTL_GUEST_##name: regs.gpr[0]=rtl_guest_##name args; break;
#include "../wine/ntdll/rtl-gates.inc"
#undef RTL_GATE_VOID
#undef RTL_GATE_RETURN
    case WALK_UNWIND:
        regs.gpr[0]=execute_walk_unwind(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
        break;
    case RTL_CREATE_UNICODE_ASCII: regs.gpr[0]=rtl_create_unicode_ascii(regs.gpr[1],regs.gpr[2]); break;
    case GET_CMDLINE: regs.gpr[0] = command_line(); break;
    case NT_ALLOC:
        regs.gpr[0]=nt_memory_call(VM_GUEST_ALLOC,regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                   stack_argument(40),stack_argument(48));
        break;
    case NT_PROTECT:
        regs.gpr[0]=nt_memory_call(VM_PROTECT,regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                   stack_argument(40),0);
        break;
    case NT_QUERY_DIRECTORY_FILE: {
        const uint64_t iosb=stack_argument(40), buffer=stack_argument(48), mask=stack_argument(80);
        const unsigned size=stack_argument(56), type=stack_argument(64);
        struct native_unicode_arg name={0};
        if (regs.gpr[2] || regs.gpr[8] || regs.gpr[9]) { regs.gpr[0]=0xc00000bb; break; }
        if (regs.gpr[1]>UINT32_MAX) { regs.gpr[0]=0xc0000008; break; }
        if (type!=1 && type!=2 && type!=3 && type!=12) { regs.gpr[0]=0xc0000003; break; }
        if (size<(type==12 ? 16 : type==3 ? 96 : 72)) { regs.gpr[0]=0xc0000004; break; }
        if (!guest_can_access(iosb,16,WRITE) || !guest_can_access(buffer,size,WRITE) ||
            (mask && !read_native_unicode(mask,&name))) { regs.gpr[0]=0xc0000005; break; }
        uint64_t args[]={buffer,size,type,(uint8_t)stack_argument(72),name.address,name.length/2,
                         (uint8_t)stack_argument(88)};
        unsigned status=browser_file_information(regs.gpr[1],5,args);
        uint64_t io[]={status,args[0]};
        guest_write(iosb,io,sizeof(io));
        regs.gpr[0]=status;
        break;
    }
    case NT_OPEN_FILE:
        /* Wine's NtOpenFile passes FILE_OPEN with no allocation or EA. */
        regs.gpr[0]=native_create_file(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],0,0,
                                     stack_argument(40),1,stack_argument(48),0,0,0);
        break;
    case NT_CREATE_PIPE:
        regs.gpr[0]=native_create_file(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],0,0,
                                     stack_argument(40),stack_argument(48),stack_argument(56),0,0,1);
        break;
    case NT_READ_FILE:
        regs.gpr[0]=regs.gpr[8] || regs.gpr[9] || stack_argument(72) ? 0xc00000bb :
            native_read_file(regs.gpr[1],regs.gpr[2],stack_argument(40),stack_argument(48),stack_argument(56),stack_argument(64));
        break;
    case NT_WRITE_FILE:
        regs.gpr[0]=regs.gpr[2] || regs.gpr[8] || regs.gpr[9] || stack_argument(72) ? 0xc00000bb :
            native_write_file(regs.gpr[1],stack_argument(40),stack_argument(48),stack_argument(56),stack_argument(64));
        break;
    case NT_CREATE_FILE:
        regs.gpr[0]=native_create_file(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40),
                                     stack_argument(48),stack_argument(56),stack_argument(64),
                                     stack_argument(72),stack_argument(80),stack_argument(88),0);
        break;
    case NT_QUERY_FILE_INFO:
    case NT_SET_FILE_INFO:
        regs.gpr[0]=file_information(service == NT_SET_FILE_INFO, regs.gpr[1], regs.gpr[2],
                                     regs.gpr[8], (unsigned)regs.gpr[9], stack_argument(40));
        break;
    case NT_QUERY_OBJECT:
        regs.gpr[0]=query_guest_object(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
        break;
    case NT_DUP_OBJECT:
        regs.gpr[0]=duplicate_guest_object(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                           stack_argument(40),stack_argument(48),stack_argument(56));
        break;
    case NT_QUERY_SYSTEM:
        regs.gpr[0]=query_guest_system_information(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
        break;
    case NT_QUERY_SYSTEM_EX:
        regs.gpr[0]=query_guest_system_information_ex(regs.gpr[1],regs.gpr[2],regs.gpr[8],
                                                      regs.gpr[9],stack_argument(40),stack_argument(48));
        break;
    case NT_QUERY_SYSTEM_TIME:
        regs.gpr[0]=query_guest_utc_time(regs.gpr[1]);
        break;
    case NT_QUERY_WNF:
        regs.gpr[0]=query_guest_wnf_state(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                         stack_argument(40),stack_argument(48));
        break;
    case NT_GET_WRITE_WATCH:
        regs.gpr[0]=query_guest_write_watch(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                           stack_argument(40),stack_argument(48),stack_argument(56));
        break;
    case NT_RESET_WRITE_WATCH:
        regs.gpr[0]=reset_guest_write_watch(regs.gpr[1],regs.gpr[2],regs.gpr[8]);
        break;
    case RTL_IS_MULTISESSION_SKU: {
        /* The NT shared page is seeded by the guest platform, never the host. */
        uint32_t shared_flags;
        guest_read(&shared_flags,EXECUTE_SHARED_USER_DATA+0x2f0,sizeof(shared_flags));
        regs.gpr[0]=(shared_flags>>8)&1; /* KUSER_SHARED_DATA.DbgMultiSessionSku */
        break;
    }
    case RTL_PUBLISH_WNF:
        regs.gpr[0]=publish_guest_wnf_state(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                          stack_argument(40));
        break;
    case RTL_SUBSCRIBE_WNF:
        regs.gpr[0]=subscribe_guest_wnf(active->pid,regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                        stack_argument(40),stack_argument(48),stack_argument(56),stack_argument(64));
        break;
    case RTL_UNSUBSCRIBE_WNF:
        regs.gpr[0]=unsubscribe_guest_wnf(regs.gpr[1]);
        break;
    case NT_CURRENT_PROCESSOR: {
        uint64_t mask=__atomic_load_n(&active->affinity,__ATOMIC_RELAXED);
        unsigned ideal=__atomic_load_n(&active->ideal_processor,__ATOMIC_RELAXED);
        regs.gpr[0]=ideal<64 && (mask & (UINT64_C(1)<<ideal)) ? ideal : __builtin_ctzll(mask);
        break;
    }
    case NT_FLUSH_PROCESS_WRITES:
        /* Exclusive mapping ownership makes every other running worker
         * cross the process-wide atomic checkpoint before we resume. */
        begin_mapping();
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        end_mapping();
        regs.gpr[0]=0;
        break;
    case NT_QUERY_PERFORMANCE_COUNTER:
        regs.gpr[0]=regs.gpr[1] ? query_performance_counter(regs.gpr[1],regs.gpr[2]) : 0xc0000005;
        break;
    case NT_LOCK_MEMORY:
    case NT_UNLOCK_MEMORY:
        begin_mapping();
        regs.gpr[0]=guest_lock_memory(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],service==NT_LOCK_MEMORY);
        end_mapping();
        break;
    case NT_FLUSH_VIEW:
        begin_mapping();
        regs.gpr[0]=guest_flush_view(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
        end_mapping();
        break;
    case GUEST_OFFER_MEMORY:
        begin_mapping();
        regs.gpr[0]=wine_vm_offer(regs.gpr[1],regs.gpr[2],regs.gpr[8]);
        end_mapping();
        break;
    case GUEST_READ_WINRT_ERROR: {
        const uintptr_t destination=regs.gpr[1], source=regs.gpr[2];
        const size_t size=regs.gpr[8];
        unsigned char copy[128];
        regs.gpr[0]=0;
        if (size && size<=sizeof(copy) && guest_can_access(source,size,READ) &&
            guest_can_access(destination,size,WRITE)) {
            guest_read(copy,source,size);
            guest_write(destination,copy,size);
            regs.gpr[0]=1;
        }
        break;
    }
    case GUEST_GET_TICK_COUNT_64: regs.gpr[0]=display_ticks(); break;
    case RTL_LOG_UNEXPECTED_CODEPATH: {
        /* The native call supplies three DWORD identifiers. Publish only
         * to the guest debug channel, without Windows telemetry or WER. */
        uint32_t fields[3];
        regs.gpr[0]=0xc0000005;
        if (guest_can_access(regs.gpr[1],sizeof(fields),READ)) {
            guest_read(fields,regs.gpr[1],sizeof(fields));
            regs.gpr[0]=gui_request(fields[0],GUI_DEBUG_STRING,DEBUG_STRING_CODEPATH,
                (uint64_t)fields[2]<<32 | fields[1]);
        }
        break;
    }
    case RTL_ENCODE_POINTER:
        regs.gpr[0]=__builtin_rotateright64(regs.gpr[1]^process_cookie,process_cookie%64);
        break;
    case RTL_DECODE_POINTER:
        regs.gpr[0]=__builtin_rotateleft64(regs.gpr[1],process_cookie%64)^process_cookie;
        break;
    case NT_CREATE_EVENT:
        regs.gpr[0]=native_create_event(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
        break;
    case NT_OPEN_MUTANT:
        regs.gpr[0]=native_sync_object(5,regs.gpr[1],regs.gpr[2],regs.gpr[8],0,0);
        break;
    case NT_COMPARE_OBJECTS: {
        unsigned values[4]={0};
        regs.gpr[0]=process_request(RPC_COMPARE_OBJECTS,regs.gpr[1],regs.gpr[2],NULL,NULL,values);
        break;
    }
    case NT_OPEN_EVENT:
        regs.gpr[0]=native_sync_object(4,regs.gpr[1],regs.gpr[2],regs.gpr[8],0,0);
        break;
    case NT_CLOSE:
        regs.gpr[0]=native_close_handle(regs.gpr[1]);
        check_invalid_close(regs.gpr[0]);
        break;
    case NT_CREATE_IO_COMPLETION:
        regs.gpr[0]=create_native_io_object(0,regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
        break;
    case NT_ALLOCATE_IO_RESERVE:
        if ((uint32_t)regs.gpr[8]==1) regs.gpr[0]=create_native_io_object(1,regs.gpr[1],0,regs.gpr[2],0);
        else regs.gpr[0]=(uint32_t)regs.gpr[8] ? 0xc000000d : 0xc00000bb;
        break;
    case NT_SET_IO_COMPLETION:
        regs.gpr[0]=post_native_io_completion(regs.gpr[1],0,0,regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
        break;
    case NT_SET_IO_COMPLETION_EX:
        regs.gpr[0]=post_native_io_completion(regs.gpr[1],regs.gpr[2],1,regs.gpr[8],regs.gpr[9],
                                              stack_argument(40),stack_argument(48));
        break;
    case NT_REMOVE_IO_COMPLETION_EX:
        regs.gpr[0]=remove_native_io_completion(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                                stack_argument(40),!!(uint8_t)stack_argument(48));
        break;
    case NT_CREATE_WAIT_PACKET:
        regs.gpr[0]=create_native_io_object(4,regs.gpr[1],regs.gpr[2],regs.gpr[8],0);
        break;
    case NT_CANCEL_WAIT_PACKET: {
        unsigned unused;
        regs.gpr[0]=regs.gpr[1]>UINT32_MAX ? 0xc0000008 :
            native_io_completion(5,regs.gpr[1],0,!!(uint8_t)regs.gpr[2],0,0,0,0,NULL,0,&unused);
        break;
    }
    case NT_ASSOCIATE_WAIT_PACKET:
        regs.gpr[0]=associate_native_wait_packet(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
            stack_argument(40),stack_argument(48),stack_argument(56),stack_argument(64));
        break;
    case NT_WAIT_SINGLE:
        regs.gpr[0]=native_wait_single(regs.gpr[1],regs.gpr[2],regs.gpr[8]);
        break;
    case NT_DELAY_EXECUTION: {
        /* The thread cannot signal during its own delay. Preserve alertable
         * wait results, and translate a completed delay into STATUS_SUCCESS. */
        uint32_t status=native_wait_single(UINT64_MAX-1,regs.gpr[1],regs.gpr[2]);
        regs.gpr[0]=status==0x102 ? 0 : status;
        break;
    }
    case NT_WAIT_MULTIPLE:
        regs.gpr[0]=wait_for_native_objects(regs.gpr[1],regs.gpr[2],regs.gpr[8],!!(uint8_t)regs.gpr[9],
                                            stack_argument(40));
        break;
    case NT_SIGNAL_AND_WAIT:
        regs.gpr[0]=signal_and_wait_for_native_object(regs.gpr[1],regs.gpr[2],!!(uint8_t)regs.gpr[8],regs.gpr[9]);
        break;
    case NT_ALPC_IDENTIFY_CLIENT: {
        unsigned char header[ALPC_HEADER_SIZE];
        unsigned result[2];
        if (regs.gpr[1]>UINT32_MAX) regs.gpr[0]=0xc0000008;
        else if (regs.gpr[8] || !regs.gpr[2]) regs.gpr[0]=0xc00000bb;
        else if (!guest_can_access(regs.gpr[2],sizeof(header),READ)) regs.gpr[0]=0xc0000005;
        else {
            guest_read(header,regs.gpr[2],sizeof(header));
            regs.gpr[0]=native_alpc_exchange(3,regs.gpr[1],0,0,0,0,0,0,0,header,sizeof(header),0,result);
            if (!regs.gpr[0]) active->impersonation_level=GUEST_IDENTIFICATION_LEVEL;
        }
        break;
    }
    case NT_IMPERSONATE_ANONYMOUS:
        /* Anonymous impersonation has no queryable token. RevertToSelf
         * clears the encoded level via ThreadImpersonationToken. */
        if (regs.gpr[1]!=UINT64_MAX-1) {
            regs.gpr[0]=regs.gpr[1] && regs.gpr[1]<=UINT32_MAX ? 0xc00000bb : 0xc0000008;
            break;
        }
        regs.gpr[0]=assign_guest_thread_token(0,&active->impersonation_level);
        if (!regs.gpr[0]) active->impersonation_level=1;
        break;
    case NT_OPEN_THREAD_TOKEN_EX:
        if ((unsigned)regs.gpr[9]) { regs.gpr[0]=0xc00000bb; break; }
        regs.gpr[9]=stack_argument(40);
        /* fall through */
    case NT_OPEN_THREAD_TOKEN:
        if (regs.gpr[1]<=UINT32_MAX) {
            unsigned result[4]={0};
            unsigned char data[PAGE];
            unsigned status=process_request(RPC_GET_THREAD_TOKEN,regs.gpr[1],0,data,NULL,result);
            regs.gpr[0]=status ? status : open_initial_thread_token(regs.gpr[2],regs.gpr[9],result[0],data);
        } else regs.gpr[0]=open_guest_thread_token(regs.gpr[1],regs.gpr[2],regs.gpr[9],active->impersonation_level);
        break;
    case NT_DUP_TOKEN:
        regs.gpr[0]=duplicate_guest_token(regs.gpr[1],regs.gpr[2],regs.gpr[8],stack_argument(40),stack_argument(48));
        break;
    case NT_FILTER_TOKEN:
        regs.gpr[0]=filter_guest_token(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                       stack_argument(40),stack_argument(48));
        break;
    case NT_SET_TOKEN:
        regs.gpr[0]=set_guest_token(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
        break;
    case NT_ADJUST_PRIVILEGES:
        regs.gpr[0]=adjust_guest_privileges(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                            stack_argument(40),stack_argument(48));
        break;
    case NT_PRIVILEGE_CHECK:
        regs.gpr[0]=check_guest_token_privileges(regs.gpr[1],regs.gpr[2],regs.gpr[8]);
        break;
    case NT_SET_THREAD_INFO:
        regs.gpr[0]=set_thread_information(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9]);
        break;
    case NT_GET_THREAD_CONTEXT:
        regs.gpr[0]=get_thread_context(regs.gpr[1],regs.gpr[2]);
        break;
    case NT_QUERY_THREAD_INFO:
        regs.gpr[0]=query_thread_information(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
        break;
    case NT_ALPC_CREATE_PORT:
        regs.gpr[0]=create_native_alpc_port(regs.gpr[1],regs.gpr[2],regs.gpr[8]);
        break;
    case NT_ALPC_DISCONNECT_PORT: {
        unsigned unused;
        regs.gpr[0]=regs.gpr[1]>UINT32_MAX ? 0xc0000008 :
            native_alpc_port(1,regs.gpr[1],regs.gpr[2],0,0,0,0,&unused);
        break;
    }
    case NT_ALPC_QUERY_PORT:
        regs.gpr[0]=query_native_alpc_port(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
        break;
    case NT_ALPC_CONNECT_PORT:
    case NT_ALPC_CONNECT_PORT_EX:
        regs.gpr[0]=connect_native_alpc_port(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
            stack_argument(40),stack_argument(48),stack_argument(56),stack_argument(64),
            stack_argument(72),stack_argument(80),stack_argument(88),(slot-2)/2==NT_ALPC_CONNECT_PORT_EX);
        break;
    case NT_ALPC_ACCEPT_PORT:
        regs.gpr[0]=accept_native_alpc_port(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
            stack_argument(40),stack_argument(48),stack_argument(56),stack_argument(64),!!(uint8_t)stack_argument(72));
        break;
    case NT_ALPC_SEND_RECEIVE:
        regs.gpr[0]=send_receive_native_alpc_port(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
            stack_argument(40),stack_argument(48),stack_argument(56),stack_argument(64));
        break;
    case NT_PULSE_EVENT:
        regs.gpr[0]=native_change_event(regs.gpr[1],regs.gpr[2],2);
        break;
    case NT_SET_EVENT:
    case NT_RESET_EVENT:
        regs.gpr[0]=native_change_event(regs.gpr[1],regs.gpr[2],(slot-2)/2==NT_SET_EVENT);
        break;
    case NT_CREATE_MUTANT:
        regs.gpr[0]=native_sync_object(0,regs.gpr[1],regs.gpr[2],regs.gpr[8],!!(uint8_t)regs.gpr[9],0);
        break;
    case NT_RELEASE_MUTANT:
        regs.gpr[0]=native_release_sync(regs.gpr[1],0,regs.gpr[2],RPC_RELEASE_MUTANT);
        break;
    case NT_OPEN_SEMAPHORE:
        regs.gpr[0]=native_sync_object(1,regs.gpr[1],regs.gpr[2],regs.gpr[8],0,0);
        break;
    case NT_CREATE_SEMAPHORE:
        regs.gpr[0]=native_sync_object(2,regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
        break;
    case NT_RELEASE_SEMAPHORE:
        regs.gpr[0]=native_release_sync(regs.gpr[1],regs.gpr[2],regs.gpr[8],RPC_RELEASE_SEMAPHORE);
        break;
    case NT_OPEN_DIRECTORY:
        regs.gpr[0]=native_open_base_directory(regs.gpr[1],regs.gpr[2],regs.gpr[8]);
        break;
    case NT_CREATE_JOB:
    case NT_OPEN_JOB:
        regs.gpr[0]=native_sync_object(service==NT_CREATE_JOB ? 7 : 8,regs.gpr[1],regs.gpr[2],regs.gpr[8],0,0);
        break;
    case NT_PROCESS_IN_JOB:
        regs.gpr[0]=request_job(1,regs.gpr[2],regs.gpr[1],0,0,0);
        break;
    case NT_ASSIGN_JOB:
    case NT_TERMINATE_JOB:
        regs.gpr[0]=request_job(service==NT_ASSIGN_JOB ? 2 : 3,regs.gpr[1],regs.gpr[2],0,0,0);
        break;
    case NT_QUERY_JOB:
    case NT_SET_JOB: {
        const int query=service==NT_QUERY_JOB;
        const unsigned size=regs.gpr[9],probe=size>GUEST_JOB_CAPACITY ? GUEST_JOB_CAPACITY : size;
        uintptr_t used=query ? stack_argument(40) : 0;
        if ((used && !guest_can_access(used,4,WRITE)) ||
            (probe && !guest_can_access(regs.gpr[8],probe,query ? WRITE : READ)))
            regs.gpr[0]=0xc0000005;
        else regs.gpr[0]=request_job(query ? 4 : 5,regs.gpr[1],regs.gpr[2],regs.gpr[8],size,used);
        break;
    }
    case NT_QUERY_VIRTUAL_MEMORY:
        regs.gpr[0]=query_guest_virtual_memory(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                               stack_argument(40),stack_argument(48));
        break;
    case NT_QUERY_SECTION:
        regs.gpr[0]=query_guest_section(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],stack_argument(40));
        break;
    case NT_CREATE_SECTION:
        regs.gpr[0]=create_guest_section(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                         stack_argument(40),stack_argument(48),stack_argument(56));
        break;
    case NT_OPEN_SECTION:
        regs.gpr[0]=open_guest_section(regs.gpr[1],regs.gpr[2],regs.gpr[8]);
        break;
    case NT_MAP_SECTION:
        regs.gpr[0]=map_guest_section(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
            stack_argument(40),stack_argument(48),stack_argument(56),stack_argument(64),
            stack_argument(72),stack_argument(80));
        break;
    case NT_UNMAP_SECTION:
    case NT_UNMAP_SECTION_EX:
        regs.gpr[0]=unmap_guest_section(regs.gpr[1],regs.gpr[2],
                                       service==NT_UNMAP_SECTION_EX ? regs.gpr[8] : 0);
        break;
    case CSR_CONNECT_BASE: {
        unsigned server=(unsigned)regs.gpr[2];
        regs.gpr[0]=connect_guest_base_server(current_peb(),server,regs.gpr[8],regs.gpr[9],stack_argument(40));
        if (server==3 && regs.gpr[0]==0xc00000bb) active->unsupported_csr=server;
        break;
    }
    case NT_FREE:
        regs.gpr[0]=nt_memory_call(VM_FREE,regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],0,0);
        break;
    case HEAP_CREATE: regs.gpr[0]=create_heap(regs.gpr[1] | (regs.gpr[8] ? 0 : 2),0,regs.gpr[8],regs.gpr[2],0,0); break;
    case RTL_CREATE_HEAP:
        regs.gpr[0]=create_rtl_heap(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                   stack_argument(40),stack_argument(48));
        break;
    case RTL_DESTROY_HEAP:
        regs.gpr[0]=destroy_guest_heap(regs.gpr[1]);
        if(!regs.gpr[0]) release_borrowed_heap(regs.gpr[1]);
        break;
    case DISPLAY_INDEXED: {
        struct { uintptr_t dst,src,palette; int w,h,dst_stride,src_stride,sw,sh; } copy;
        guest_read(&copy,regs.gpr[1],sizeof(copy));
        if (copy.w<=0 || copy.h<=0 || copy.sw<=0 || copy.sh<=0) break;
        uint32_t palette[256],pixels[256];
        uint8_t indexes[16384];
        guest_read(palette,copy.palette,sizeof(palette));
        int previous=-1;
        unsigned first=0,count=0;
        for(int row=0;row<copy.h;row++) {
            int sy=(int64_t)row*copy.sh/copy.h;
            if(sy!=previous) count=0;
            previous=sy;
            for(unsigned x=0;x<(unsigned)copy.w;x+=256) {
                unsigned n=copy.w-x<256 ? copy.w-x : 256;
                for (unsigned i=0;i<n;i++) {
                    unsigned sx=copy.sw==copy.w ? x+i : (uint64_t)(x+i)*copy.sw/copy.w;
                    /* The scratch row is a cache, not a limit on the bitmap.
                     * Start at the next sampled column on wide downscales. */
                    if (sx-first>=count) {
                        first=sx;
                        count=copy.sw-first;
                        if (count>sizeof(indexes)) count=sizeof(indexes);
                        guest_read(indexes,copy.src+(int64_t)sy*copy.src_stride+first,count);
                    }
                    pixels[i]=palette[indexes[sx-first]];
                }
                guest_write(copy.dst+4ull*x,pixels,4*n);
            }
            copy.dst+=copy.dst_stride;
        }
        break;
    }
    case DISPLAY_AUDIO: regs.gpr[0]=display_audio(regs.gpr[1],regs.gpr[2]); break;
    case HEAP_VALIDATE:
        regs.gpr[0]=guest_can_access(regs.gpr[1],sizeof(uintptr_t),READ) &&
            heap_validate(regs.gpr[1],regs.gpr[2],regs.gpr[8]);
        break;
    case LOAD_LIBRARY_A: regs.gpr[0]=load_library_a(regs.gpr[1]); break;
    case LOAD_LIBRARY_W: regs.gpr[0]=load_library_w(regs.gpr[1]); break;
    case GET_PROC_ADDRESS: regs.gpr[0]=get_proc_address(regs.gpr[1],regs.gpr[2]); break;
    case FLS_ALLOC:
        regs.gpr[0] = guest_can_access(regs.gpr[2],4,WRITE) &&
            (!regs.gpr[1] || guest_can_access(regs.gpr[1],1,EXEC))
            ? fls_alloc(regs.gpr[1],regs.gpr[2]) : 0xc0000005;
        break;
    case FLS_FREE: regs.gpr[0] = fls_free(regs.gpr[1]); break;
    case FLS_GET:
        regs.gpr[0] = guest_can_access(regs.gpr[2],8,WRITE)
            ? fls_get(regs.gpr[1],regs.gpr[2]) : 0xc0000005;
        break;
    case FLS_SET: regs.gpr[0] = fls_set(regs.gpr[1],regs.gpr[2]); break;
    case FLS_PROCESS: fls_process(regs.gpr[1],regs.gpr[2]); break;
    case LDR_LOAD_DLL: {
        struct native_unicode_arg name;
        uint32_t characteristics=0;
        uint64_t path=regs.gpr[1], flags=regs.gpr[2], output=regs.gpr[9];
        if (!read_native_unicode(regs.gpr[8],&name) || !guest_can_access(output,8,WRITE) ||
            (flags && !guest_can_access(flags,sizeof(characteristics),READ))) {
            regs.gpr[0]=0xc0000005;
            break;
        }
        if (flags) guest_read(&characteristics,flags,sizeof(characteristics));
        /* This signature also accepts an encoded LoadLibraryEx search mask
         * in place of a path. Don't widen an unsupported restricted lookup. */
        if (characteristics || (path && path!=9 && (!(path&1) || (path&~0x1f01ULL)))) {
            regs.gpr[0]=0xc00000bb;
            break;
        }
        /* Translate Wine's tagged masks to loader-port.c's search_policy. */
        uint32_t mask=path & 0x1f00;
        uint32_t policy=path==9 ? 3 : mask==0x800 ? 1 : mask==0x1000 ? 2 : mask;
        regs.gpr[0]=ldr_load(name.address,name.length/2,output,policy);
        break;
    }
    case GET_DLL_HANDLE: {
        struct native_unicode_arg name;
        uint64_t output = regs.gpr[9];
        if (!read_native_unicode(regs.gpr[8],&name) || !guest_can_access(output,8,WRITE)) {
            regs.gpr[0]=0xc0000005;
            break;
        }
        // The mapped module list, rather than a native ntdll hash table,
        // owns module identity in Execute. Lookups neither load nor pin.
        uintptr_t handle = find_module(name.address,name.length/2);
        if (handle) guest_write(output,&handle,sizeof(handle));
        regs.gpr[0] = handle ? 0 : 0xc0000135;
        break;
    }
    case LDR_PROC:
    case LDR_PROC_EX:
    case LDR_PROC_CALLER: {
        uint64_t output = regs.gpr[9];
        struct native_unicode_arg name = {0};
        if (service != LDR_PROC && (uint32_t)stack_argument(40)) {
            regs.gpr[0]=0xc00000bb; /* Extended native flags are not implemented. */
            break;
        }
        if ((regs.gpr[2] && !guest_can_access(regs.gpr[2],sizeof(name),READ)) ||
            !guest_can_access(output,8,WRITE)) {
            regs.gpr[0]=0xc0000005;
            break;
        }
        if (regs.gpr[2]) {
            guest_read(&name,regs.gpr[2],sizeof(name)); /* ANSI_STRING shares the header layout. */
            if (!name.length || name.length > name.capacity) {
                regs.gpr[0]=0xc000000d;
                break;
            }
            if (!guest_can_access(name.address,name.length,READ)) {
                regs.gpr[0]=0xc0000005;
                break;
            }
        }
        regs.gpr[0]=find_procedure(regs.gpr[1],name.address,name.length,regs.gpr[8],output);
        break;
    }
    case RESOLVE_DELAY:
        regs.gpr[0] = resolve_delay(regs.gpr[1],regs.gpr[2],regs.gpr[8],regs.gpr[9],
                                    stack_argument(40),stack_argument(48));
        break;
    case DOS_ERROR: regs.gpr[0]=wine_error(regs.gpr[1]); break;
    case RTL_DOS_ERROR_TEB: regs.gpr[0]=wine_error_teb(regs.gpr[1]); break;
    case RTL_LAST_STATUS: regs.gpr[0]=wine_last_status(); break;
    case RTL_SET_ERROR_STATUS: wine_set_error_status(regs.gpr[1]); break;
    case EXCHANGE_SOFTWARE_FILTER:
        regs.gpr[0]=execute_exchange_guest_software_filter(regs.gpr[1]);
        break;
    case DISPATCH_SOFTWARE_RAISE:
        /* Body return PC of the exact bundled RtlRaiseException, not an
         * arbitrary software breakpoint. No guest invocation through JS. */
        if (software_raise_ntdll_base && guest_can_access(regs.gpr[4],8,READ) &&
            stack_argument(0)==software_raise_ntdll_base+EXECUTE_SOFTWARE_RAISE_RETURN_RVA)
            exit_process(execute_guest_software_terminal(regs.gpr[1],regs.gpr[2],(unsigned)regs.gpr[8]));
        regs.gpr[0]=0xc00000bb;
        break;
    case UNSUPPORTED_SOFTWARE_RAISE:
        if (software_raise_ntdll_base && guest_can_access(regs.gpr[4],8,READ)) {
            const uintptr_t caller=stack_argument(0);
            if (caller==software_raise_ntdll_base+EXECUTE_SOFTWARE_RAISE_DEBUGGER_RVA ||
                caller==software_raise_ntdll_base+EXECUTE_SOFTWARE_RAISE_ERROR_RVA)
                exit_process(0xc00000bb);
        }
        regs.gpr[0]=0xc00000bb;
        break;
    case CALL_DIRECT_UNHANDLED_FILTER:
        regs.gpr[0]=(uint32_t)execute_direct_unhandled_filter(regs.gpr[1]);
        break;
    case TERMINATE_GUEST_PROCESS:
        regs.gpr[0]=terminate_guest_process(regs.gpr[1],(uint32_t)regs.gpr[2]);
        break;
    case EXIT_PROCESS: exit_process((uint32_t)regs.gpr[1]);
    }
    /* A verified non-callback gate can resume without a round trip
     * through JS. Never hold pins or a CPU across Wine (including waits).
     * Recheck mappings and debit the original scheduling quantum. */
    if (active->trace_pulmu) {
        --active->service_depth;
        if (trace_service) active->service_ms += pulmu_clock() - active->cpu_ms - service_start;
    }
    if (resume_leaf && active->icount - start < quantum) goto resume;
    return 0;
}
EXPORT("step") int worker_step(void) { return step(1,BATCH_LEAVES); }
#ifdef EXECUTE_PULMU_CPU
EXPORT("stepWorker") int idle_worker_step(void) { return step(1,BATCH_LEAVES|YIELD_WORKER_WAITS); }
EXPORT("workerWaitHandle") uint32_t worker_wait_handle(unsigned kind) {
    return regs.gpr[kind==STEP_WAIT_PAIR ? 8 : 1];
}
EXPORT("workerWaitArg") uint64_t worker_wait_arg(unsigned kind) {
    return kind==STEP_WAIT_PAIR ? regs.gpr[9] : (uint32_t)regs.gpr[2];
}
EXPORT("finishWorkerWait") void finish_worker_wait(unsigned kind, uint32_t status) {
    /* Match kernelbase's WaitForSingleObjectEx NT_ERROR conversion. */
    if (kind==STEP_WAIT_SINGLE && (status>>30)==3) {
        set_last_error(wine_error_teb(status));
        status=UINT32_MAX;
    }
    regs.gpr[0]=status;
}
#endif
EXPORT("exitCode") uint32_t get_exit_code(void) { return active->return_value; }
EXPORT("pc") uint64_t get_pc(void) { return regs.rip; }
/* Same virtual counter as kwemu's RDTSC. */
EXPORT("threadCycles") uint64_t get_thread_cycles(void)
{
    return active ? active->icount*10+active->tsc_offset : 0;
}

__attribute__((import_module("browser"),import_name("callbackFault"),noreturn))
extern void callback_fault(int event, uint64_t callback, uint64_t pc);

static uint64_t enter_guest_callback(uint64_t pc, uint64_t arg1, uint64_t arg2, uint64_t arg3, uint64_t arg4) {
    return enter_guest_with_stack(pc,arg1,arg2,arg3,arg4,0);
}

static uint64_t enter_guest_with_stack(uint64_t pc,uint64_t arg1,uint64_t arg2,uint64_t arg3,uint64_t arg4,
                                       unsigned stack_args) {
    process_regs saved = regs;
    uint32_t prior_return = active->return_value;
    regs.rip = pc;
    regs.gpr[4] = ((saved.gpr[4]-32-8*stack_args) & ~(uint64_t)15) - 40;
    /* The callback trampoline pushes a return address without retiring an
     * emulated CALL. Commit the guard page just as the CPU fault path would. */
    if (regs.gpr[4]>=active->stack_bottom && regs.gpr[4]<active->stack_limit) {
        uint32_t status=grow_guest_stack(active->teb,active->stack_bottom,&active->stack_limit,regs.gpr[4]);
        if (status) guest_memory_fault(regs.gpr[4],WRITE,status);
    }
    guest_write(regs.gpr[4],&gates,8);
    for (unsigned i=0;i<stack_args;i++) {
        uint64_t value;
        guest_read(&value,saved.gpr[4]+40+8*i,8);
        guest_write(regs.gpr[4]+40+8*i,&value,8);
    }
    regs.gpr[1] = arg1;
    regs.gpr[2] = arg2;
    regs.gpr[8] = arg3;
    regs.gpr[9] = arg4;
    /* A CPU slice is a scheduling boundary, not a callback lifetime. */
    for (;;) {
        int result=step(0,0);
        if (result==2) {
            uint64_t value=regs.gpr[0];
            regs=saved;
            active->return_value=prior_return;
            return value;
        }
        if (result) callback_fault(-result,pc,regs.rip);
    }
}

WINE_IMPORT("execute_seh_filter_owned_v1")
extern int execute_seh_filter_owned_v1(uintptr_t);

static uint64_t guest_software_top_filter;

/* This private exchange matches the pointer-cell semantics of the Win32
 * setter, including NULL and return-previous. Registration is process-owned
 * across Workers, not tied to a browser callback thread. Not a PE export. */
EXPORT("executeExchangeGuestSoftwareFilterV1")
uint64_t execute_exchange_guest_software_filter(uint64_t filter)
{
    return __atomic_exchange_n(&guest_software_top_filter,filter,__ATOMIC_ACQ_REL);
}

static int software_stack_contains(const struct guest_thread *thread,uintptr_t va,size_t size)
{
    return va>=thread->stack_limit && va<thread->stack_top &&
           size<=thread->stack_top-va;
}

/* Only normal return is supported. A filter cannot resume an exception
 * through this call. Existing CLR/GUI/FLS callbacks are untouched. */
static int call_guest_software_filter(uint64_t filter,uintptr_t packet,
    uintptr_t callback_rsp,uint64_t proof_version,int32_t *decision)
{
    struct guest_thread *thread=active;
    const process_regs saved=regs;
    const uint32_t previous=thread->return_value;
    int returned=0;
    thread->software_entry_pc=filter;
    thread->software_map_version=proof_version;
    regs.rip=filter;
    regs.gpr[4]=callback_rsp;
    regs.gpr[1]=packet;
    for (;;) {
        const int action=step(1,0);
        if (action==2) {
            *decision=(int32_t)regs.gpr[0];
            returned=1;
            break;
        }
        if (action) break;
    }
    thread->software_entry_pc=0;
    regs=saved;
    thread->return_value=previous;
    return returned;
}

struct amd64_guest_context {
    uint64_t home[6];
    uint32_t flags,mxcsr;
    uint16_t cs,ds,es,fs,gs,ss;
    uint32_t eflags;
    uint64_t debug[6],gpr[16],rip;
    uint8_t extended[0x4d0-0x100];
};
_Static_assert(sizeof(struct amd64_guest_context)==0x4d0 &&
               offsetof(struct amd64_guest_context,rip)==0xf8,"AMD64 exception CONTEXT");

static void save_exception_context(struct amd64_guest_context *saved,uintptr_t ip)
{
    saved->flags=0x100007; /* CONTEXT_CONTROL | INTEGER | SEGMENTS */
    saved->mxcsr=regs.mxcsr;
    saved->cs=regs.cs;
    saved->ds=regs.ds;
    saved->es=regs.es;
    saved->fs=regs.fs;
    saved->gs=regs.gs;
    saved->ss=regs.ss;
    saved->eflags=process_read_flags(&regs);
    for (unsigned i=0;i<16;i++) saved->gpr[i]=regs.gpr[i];
    saved->rip=ip;
}

struct memory_fault_frame {
    struct amd64_guest_context context;
    uint8_t context_ex[0x20];
    struct execute_exception_record64 record;
    uint64_t align;
    struct { uint64_t rip,cs,eflags,rsp,ss; } machine;
    uint64_t align2;
};
_Static_assert(offsetof(struct memory_fault_frame,record)==0x4f0 &&
               offsetof(struct memory_fault_frame,machine)==0x590 &&
               sizeof(struct memory_fault_frame)==0x5c0,"AMD64 exception dispatcher frame");

/* The interrupted thread continues at a private entry in the bundled
 * ntdll. No host callback is active across a guest unwind or suspension. */
static int deliver_memory_fault(uint64_t address,unsigned access)
{
    const uint64_t entry=software_raise_ntdll_base+EXECUTE_DISPATCH_MEMORY_FAULT_RVA;
    uintptr_t sp=regs.gpr[4];
    if (!software_raise_ntdll_base || !active->teb || sp>active->stack_top ||
        sp<active->stack_bottom+sizeof(struct memory_fault_frame)+16 ||
        !guest_can_access(entry,1,EXEC)) return 0;
    sp=(sp-sizeof(struct memory_fault_frame))&~(uintptr_t)15;
    if (sp<active->stack_limit &&
        grow_guest_stack(active->teb,active->stack_bottom,&active->stack_limit,sp)) return 0;
    if (!guest_can_access(sp,sizeof(struct memory_fault_frame),READ|WRITE)) return 0;
    struct memory_fault_frame frame={
        .record={.code=0xc0000005u,.address=regs.rip,.argument_count=2,
                 .arguments={access==EXEC ? 8u : access==WRITE, address}},
        .machine={regs.rip,regs.cs,process_read_flags(&regs),regs.gpr[4],regs.ss}
    };
    save_exception_context(&frame.context,regs.rip);
    frame.context.flags|=8; /* The guest entry saves CONTEXT_FLOATING_POINT. */
    guest_write(sp,&frame,sizeof(frame));
    regs.gpr[4]=sp;
    regs.rip=entry;
    return 1;
}

/* On an exhausted search retain the original fault diagnostic. */
static void unhandled_memory_fault(void)
{
    const uintptr_t sp=regs.gpr[4];
    if (!software_stack_contains(active,sp,sizeof(struct memory_fault_frame)) ||
        !guest_can_access(sp,sizeof(struct memory_fault_frame),READ)) return;
    struct execute_exception_record64 record;
    guest_read(&record,sp+offsetof(struct memory_fault_frame,record),sizeof(record));
    if (record.code!=0xc0000005u || record.argument_count!=2) return;
    regs.rip=record.address;
    guest_fault(record.arguments[1],record.arguments[0]==8 ? EXEC : record.arguments[0] ? WRITE : READ);
}

/* For a retired AMD64 INT3 the caller supplies the trap address. For an
 * invalid handle the exception resumes after the failed operation. */
static void dispatch_guest_exception(unsigned code,uintptr_t ip)
{
    enum { invalid_disposition=0xc0000026u, context_control_integer_segments=0x100007 };
    struct amd64_guest_context saved={0};
    struct guest_thread *thread=active;
    const uintptr_t sp=regs.gpr[4];
    if (thread->software_dispatching || sp<thread->stack_limit+sizeof(saved)+512)
        exit_process(code);
    const uintptr_t context=(sp-sizeof(saved))&~(uintptr_t)15;
    const uintptr_t record=context-sizeof(struct execute_exception_record64);
    const uintptr_t packet=record-sizeof(struct execute_exception_pointers64);
    const uintptr_t scratch=packet-sizeof(struct execute_static_search_result_v1);
    const uintptr_t callback_sp=(scratch&~(uintptr_t)15)-72;
    const struct execute_exception_record64 exception={
        .code=code,.address=ip,.argument_count=code==0x80000003u
    };
    const struct execute_exception_pointers64 pointers={record,context};
    save_exception_context(&saved,ip);
    const uint64_t filter=__atomic_load_n(&guest_software_top_filter,__ATOMIC_ACQUIRE);
    if (!filter) exit_process(code);
    thread->software_dispatching=1;
    begin_mapping();
    struct execute_static_search_result_v1 search;
    const int stack_ok=software_stack_contains(thread,callback_sp,sp-callback_sp) &&
        guest_can_access(callback_sp,sp-callback_sp,READ|WRITE) &&
        guest_can_access(ip,1,EXEC);
    int dispatch=0;
    if (stack_ok && execute_seh_filter_owned_v1(filter)) {
        guest_write(context,&saved,sizeof(saved));
        guest_write(record,&exception,sizeof(exception));
        guest_write(packet,&pointers,sizeof(pointers));
        guest_write(callback_sp,&gates,8);
        if (thread->seh_root_entry &&
            !execute_seh_search_static_v1(context,scratch,thread->stack_limit,thread->stack_top,
                                          thread->seh_root_entry,thread->stack_top-40,gates)) {
            guest_read(&search,scratch,sizeof(search));
            dispatch=search.action==EXECUTE_STATIC_SEARCH_EXHAUSTED;
        }
    }
    const uint64_t proof_version=mapping_version;
    end_mapping();
    int32_t decision=0;
    if (!dispatch || !call_guest_software_filter(filter,packet,callback_sp,proof_version,&decision))
        exit_process(code);
    if (decision==0 || decision==1) exit_process(code);
    if (decision!=-1) exit_process(invalid_disposition);
    begin_mapping();
    const int readable=guest_can_access(context,sizeof(saved),READ);
    if (readable) guest_read(&saved,context,sizeof(saved));
    const int valid=readable && saved.flags==context_control_integer_segments &&
        saved.cs==regs.cs && saved.ds==regs.ds && saved.es==regs.es &&
        saved.fs==regs.fs && saved.gs==regs.gs && saved.ss==regs.ss && saved.rip &&
        guest_can_access(saved.rip,1,EXEC) && software_stack_contains(thread,saved.gpr[4],8);
    end_mapping();
    if (!valid) exit_process(invalid_disposition);
    for (unsigned i=0;i<16;i++) regs.gpr[i]=saved.gpr[i];
    regs.rip=saved.rip;
    const uint32_t user_flags=0x240dd5;
    process_write_flags(&regs,(process_read_flags(&regs)&~(uint64_t)user_flags)|(saved.eflags&user_flags));
    thread->software_dispatching=0;
}

static uint32_t invoke_guest_software_filter(uint64_t filter,uintptr_t packet,
    uintptr_t callback_rsp,uint64_t proof_version,uint32_t exception_code,unsigned flags)
{
    int32_t decision;
    if (!call_guest_software_filter(filter,packet,callback_rsp,proof_version,&decision))
        return 0xc00000bb;
    switch (decision) {
    case 0: /* EXCEPTION_CONTINUE_SEARCH, already at the entered root */
    case 1: /* EXCEPTION_EXECUTE_HANDLER, normal terminal disposition */
        return exception_code;
    case -1:
        return (flags&1) ? 0xc0000025 : 0xc00000bb;
    default:
        return 0xc0000026; /* STATUS_INVALID_DISPOSITION */
    }
}

/* Direct KernelBase UnhandledExceptionFilter(EXCEPTION_POINTERS *), not Raise.
 * In the admitted non-debugger customer-software case, invoke the same
 * process-owned filter, passing the caller's original explicit pair. Return
 * the LONG to the caller; no frame search, process exit, or resumption. */
int32_t execute_direct_unhandled_filter(uintptr_t pair_va)
{
    enum { context_size=0x4d0, continue_search=0, execute_handler=1 };
    struct guest_thread *thread=active;
    if (!thread || !thread->teb || thread->software_dispatching || (pair_va&7))
        return continue_search;
    const uintptr_t live=thread->context.gpr[4];
    if (!software_stack_contains(thread,live,8) || live<thread->stack_limit+128)
        return continue_search;
    struct execute_exception_pointers64 pair;
    struct execute_exception_record64 record;
    struct execute_exception_origin64 origin;
    uintptr_t filter=0;
    uint64_t proof_version=0;
    int32_t decision=continue_search;
    const uintptr_t callback_rsp=(live&~(uintptr_t)15)-72;
    thread->software_dispatching=1;
    begin_mapping();
    if (!guest_can_access(pair_va,sizeof(pair),READ)) goto done;
    guest_read(&pair,pair_va,sizeof(pair));
    if (!pair.record || !pair.context || (pair.record&7) || (pair.context&15) ||
        !guest_can_access(pair.record,sizeof(record),READ) ||
        !guest_can_access(pair.context,context_size,READ)) goto done;
    guest_read(&record,pair.record,sizeof(record));
    guest_read(&origin,pair.context,sizeof(origin));
    /* Nested (0x10), chained, system/debuggee, invalid or foreign-thread
     * context isn't admitted. ContinueSearch leaves handling to the caller. */
    if (record.chained || record.argument_count>15 || (record.flags&~1u) ||
        (record.code&0x30000000u)!=0x20000000u || (origin.flags&0x100001)!=0x100001 ||
        !origin.rip || origin.rip!=record.address ||
        !software_stack_contains(thread,origin.rsp,8) ||
        !guest_can_access(origin.rip,1,EXEC) ||
        !guest_can_access(callback_rsp,40,WRITE)) goto done;
    const uintptr_t peb=current_peb();
    uint8_t debugged;
    if (!peb || !guest_can_access(peb+2,1,READ)) goto done;
    guest_read(&debugged,peb+2,1);
    if (debugged) goto done;
    filter=__atomic_load_n(&guest_software_top_filter,__ATOMIC_ACQUIRE);
    if (filter) {
        if (!execute_seh_filter_owned_v1(filter)) {
            filter=0;
            goto done;
        }
        guest_write(callback_rsp,&gates,8);
        proof_version=mapping_version;
    } else decision=execute_handler; /* Pinned Wine's no-debugger fallback. */
done:
    end_mapping();
    if (filter) {
        int32_t result;
        if (call_guest_software_filter(filter,pair_va,callback_rsp,proof_version,&result))
            decision=result==continue_search ? execute_handler : result;
    }
    thread->software_dispatching=0;
    return decision;
}

/* Internal software Raise terminal decision. The pinned real Raise frontend
 * supplies the original first-chance pair via fixture-only ingress presently.
 * No synthesized hardware faults, raised native exceptions, guest resumption,
 * unsupported handler suppression, or public DLL export is implied here. */
EXPORT("executeGuestSoftwareTerminalV1")
uint32_t execute_guest_software_terminal(uintptr_t record_va,uintptr_t context_va,
                                        unsigned first_chance)
{
    enum { context_size=0x4d0 };
    struct guest_thread *thread=active;
    if (!thread || !thread->seh_root_entry || thread->software_dispatching || first_chance!=1)
        return 0xc00000bb;
    const uintptr_t live=thread->context.gpr[4];
    if ((record_va&7) || (context_va&15) || record_va<live || context_va<live ||
        !software_stack_contains(thread,record_va,sizeof(struct execute_exception_record64)) ||
        !software_stack_contains(thread,context_va,context_size) ||
        (record_va<=context_va ? context_va-record_va<sizeof(struct execute_exception_record64)
                               : record_va-context_va<context_size) ||
        live<thread->stack_limit+256) return 0xc000000d;
    const uintptr_t scratch=(live-96)&~(uintptr_t)15;
    const uintptr_t callback_rsp=scratch-72;
    struct execute_exception_record64 record;
    struct execute_exception_origin64 origin;
    uintptr_t filter=0;
    uint64_t proof_version=0;
    uint32_t status=0xc0000005;
    struct execute_static_search_result_v1 search;
    thread->software_dispatching=1;
    begin_mapping();
    if (!guest_can_access(record_va,sizeof(record),READ) ||
        !guest_can_access(context_va,context_size,READ) ||
        !guest_can_access(scratch,sizeof(search),READ|WRITE) ||
        !guest_can_access(callback_rsp,40,WRITE)) goto unlock;
    guest_read(&record,record_va,sizeof(record));
    guest_read(&origin,context_va,sizeof(origin));
    if (record.chained || record.argument_count>15 || (record.flags&~1u) ||
        (origin.flags&0x100003)!=0x100003 || origin.rcx!=record_va ||
        origin.rip!=record.address || !origin.rip || origin.rsp<=live ||
        !software_stack_contains(thread,origin.rsp,8)) {
        status=0xc000000d;
        goto unlock;
    }
    /* First slice: customer-defined software exceptions. System exception
     * codes, real hardware faults, handler search/resume are not relabeled. */
    if ((record.code&0x30000000u)!=0x20000000u) {
        status=0xc00000bb;
        goto unlock;
    }
    status=execute_seh_search_static_v1(context_va,scratch,thread->stack_limit,
             thread->stack_top,thread->seh_root_entry,thread->stack_top-40,gates);
    if (status) goto unlock;
    guest_read(&search,scratch,sizeof(search));
    if (search.action!=EXECUTE_STATIC_SEARCH_EXHAUSTED) {
        status=0xc00000bb; /* An unhandled candidate isn't an exhausted stack. */
        goto unlock;
    }
    filter=__atomic_load_n(&guest_software_top_filter,__ATOMIC_ACQUIRE);
    status=record.code;
    if (filter) {
        if (!execute_seh_filter_owned_v1(filter)) {
            status=0xc000000d;
            filter=0;
            goto unlock;
        }
        const struct execute_exception_pointers64 pointers={record_va,context_va};
        guest_write(scratch,&pointers,sizeof(pointers));
        guest_write(callback_rsp,&gates,8);
        proof_version=mapping_version;
    }
unlock:
    end_mapping();
    if (filter) status=invoke_guest_software_filter(filter,scratch,callback_rsp,proof_version,
                                                     record.code,record.flags);
    thread->software_dispatching=0;
    return status;
}

EXPORT("initializeNativeNls") int initialize_native_nls(uintptr_t init,uintptr_t reset,
        uintptr_t ansi,uintptr_t oem,uintptr_t cases) {
    uintptr_t heap=process_heap_handle();
    uintptr_t tables=heap_alloc(heap,8,256);
    if (!tables) return 0;
    set_guest_nls_peb(current_peb(), ansi, oem, cases);
    enter_guest_callback(init,ansi,oem,cases,tables);
    enter_guest_callback(reset,tables,0,0,0);
    return heap_free(heap,0,tables);
}

EXPORT("enter_fls_callback") void enter_fls_callback(uint64_t pc, uint64_t value) {
    (void)enter_guest_callback(pc,value,0,0,0);
}
EXPORT("enter_delay_hook") uint64_t enter_delay_hook(uint64_t pc, uint64_t arg, uint64_t data) {
    return enter_guest_callback(pc,arg,data,0,0);
}

__attribute__((import_module("browser"),import_name("dllAttachFailed")))
extern void dll_attach_failed(uint64_t pc, unsigned error, unsigned unsupported_csr);

EXPORT("enter_dll") int enter_dll(uint64_t pc, uint64_t image, unsigned reason, uint64_t reserved) {
    unsigned previous_csr=active->unsupported_csr;
    active->unsupported_csr=0;
    int success = (uint32_t)enter_guest_callback(pc,image,reason,reserved,0)!=0;
    unsigned unsupported_csr=active->unsupported_csr;
    active->unsupported_csr=previous_csr;
    if (!success && reason == 1) dll_attach_failed(pc,last_error(),unsupported_csr);
    return success;
}
