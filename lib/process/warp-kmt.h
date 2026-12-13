/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "warp-kmt-abi.h"

/* Guest-local KMT handles for a verified Windows WARP software driver. */
enum warp_kmt_operation {
    WARP_ENUM2, WARP_OPEN, WARP_CLOSE, WARP_QUERY,
    WARP_CREATE_DEVICE, WARP_DESTROY_DEVICE, WARP_CREATE_CONTEXT, WARP_DESTROY_CONTEXT,
    WARP_OPEN_NAME, WARP_DISPLAY_MODES, WARP_SET_VIDPN_OWNER, WARP_SET_DISPLAY_MODE,
    WARP_SET_GAMMA, WARP_DEVICE_STATE, WARP_WAIT_VBLANK, WARP_ESCAPE,
    WARP_CREATE_PAGING_QUEUE, WARP_DESTROY_PAGING_QUEUE,
    WARP_CREATE_ALLOCATION, WARP_LOCK_ALLOCATION, WARP_UNLOCK_ALLOCATION, WARP_DESTROY_ALLOCATION,
    WARP_CREATE_MONITORED_FENCE, WARP_DESTROY_MONITORED_FENCE, WARP_WAIT_FENCE, WARP_SIGNAL_FENCE,
    WARP_SUBMIT_COMMAND, WARP_SHARE_OBJECTS, WARP_QUERY_NT_RESOURCE, WARP_OPEN_NT_RESOURCE,
    WARP_QUEUED_LIMIT, WARP_SET_CONTEXT_PRIORITY, WARP_GET_CONTEXT_PRIORITY,
    WARP_CONFIGURE_SHARED_RESOURCE, WARP_PRESENT, WARP_KMT_OPERATIONS
};
enum warp_kmt_kind {
    WARP_ADAPTER=1, WARP_DEVICE, WARP_CONTEXT, WARP_PAGING_QUEUE, WARP_FENCE, WARP_ALLOCATION,
    WARP_MONITORED_FENCE, WARP_RESOURCE, WARP_BACKING, BROWSER_KMT_ADAPTER,
};
enum {
    WARP_INVALID_PARAMETER=0xc000000d, WARP_INVALID_HANDLE=0xc0000008,
    WARP_NO_MEMORY=0xc0000017, WARP_ACCESS_VIOLATION=0xc0000005,
    WARP_NOT_SUPPORTED=0xc00000bb, WARP_BUFFER_TOO_SMALL=0xc0000023,
};
static uint64_t warp_kmt_pcs[WARP_KMT_OPERATIONS];
static uint64_t warp_kmt_driver;
/* The browser DXGI factory exposes one process-local adapter, LUID 1.
 * Permit display capability queries without enabling the WARP command path. */
static unsigned browser_adapter_kind;
EXPORT("setBrowserAdapterKind") void set_browser_adapter_kind(unsigned kind)
{
    __atomic_store_n(&browser_adapter_kind,kind<=2?kind:0,__ATOMIC_RELEASE);
}
static uint32_t warp_kmt_next=0x40000000;
static struct warp_kmt_handle {
    uint32_t id, parent;
    enum warp_kmt_kind kind;
    uintptr_t view_address,client_cookie;
    int32_t priority;
    uint8_t dwm_access;
    uint32_t allocation_bytes,locks,backing,submission,queued_limit,presented_binding;
    /* WARP's single-allocation NT resource owns its two private descriptors.
     * The caller's buffers are only valid for the duration of creation. */
    uint8_t runtime_data[104], allocation_data[96];
} warp_kmt_handles[WARP_KMT_HANDLE_LIMIT];

EXPORT("bindWarpKmtPC") void bind_warp_kmt_pc(unsigned op,uint64_t pc)
{
    uint64_t unset=0;
    if (op<WARP_KMT_OPERATIONS && pc)
        __atomic_compare_exchange_n(&warp_kmt_pcs[op],&unset,pc,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}

EXPORT("enableGuestWarpKmt") void enable_guest_warp_kmt(uint64_t version)
{
    uint64_t unset=0;
    /* Zero is the disabled state. The trusted browser may know the DLL
     * is available before it has readable version metadata. */
    __atomic_compare_exchange_n(&warp_kmt_driver,&unset,version ? version : UINT64_MAX,
                                0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}

static uint64_t warp_kmt_profile(void)
{
    return __atomic_load_n(&warp_kmt_driver,__ATOMIC_ACQUIRE);
}

static struct warp_kmt_handle *find_warp_kmt_handle(uint32_t id,enum warp_kmt_kind kind)
{
    if (id) for (unsigned i=0;i<WARP_KMT_HANDLE_LIMIT;i++) {
        struct warp_kmt_handle *object=&warp_kmt_handles[i];
        if (object->id==id && object->kind==kind) return object;
    }
    return 0;
}

static uint32_t create_warp_kmt_handle(enum warp_kmt_kind kind,uint32_t parent)
{
    for (unsigned i=0;i<WARP_KMT_HANDLE_LIMIT;i++) {
        struct warp_kmt_handle *object=&warp_kmt_handles[i];
        if (!object->id && warp_kmt_next<0x7fffffffu) {
            *object=(struct warp_kmt_handle){++warp_kmt_next,parent,kind};
            return object->id;
        }
    }
    return 0;
}

static void close_warp_kmt_handle(struct warp_kmt_handle *object)
{
    if (object->kind!=WARP_CONTEXT && object->kind!=WARP_FENCE)
        for (unsigned i=0;i<WARP_KMT_HANDLE_LIMIT;i++) {
            struct warp_kmt_handle *child=&warp_kmt_handles[i];
            if (child->id && child->parent==object->id) close_warp_kmt_handle(child);
        }
    if (object->view_address && !object->backing) discard_guest_data_view(object->view_address);
    object->id=0;
}

static uint32_t enumerate_warp_kmt_adapters(uint64_t counts)
{
    struct { uint32_t count,pad; uint64_t entries; } request;
    if (!guest_can_access(counts,sizeof(request),READ) || !guest_can_access(counts,4,WRITE))
        return WARP_INVALID_PARAMETER;
    guest_read(&request,counts,sizeof(request));
    if (request.entries && !request.count) return WARP_BUFFER_TOO_SMALL;
    uint32_t count=request.entries ? 0 : 34;
    if (request.entries && warp_kmt_profile()) {
        struct { uint32_t handle,luid_low,luid_high,sources,precise; } adapter={0,EXECUTE_WARP_LUID,0,0,0};
        if (!guest_can_access(request.entries,sizeof(adapter),WRITE)) return WARP_ACCESS_VIOLATION;
        adapter.handle=create_warp_kmt_handle(WARP_ADAPTER,0);
        if (!adapter.handle) return WARP_NO_MEMORY;
        count=1;
        guest_write(request.entries,&adapter,sizeof(adapter));
    }
    guest_write(counts,&count,sizeof(count));
    return 0;
}

static uint32_t query_warp_kmt_adapter(uint64_t address)
{
    struct { uint32_t handle,type; uint64_t data; uint32_t size,pad; } request;
    if (!guest_can_access(address,sizeof(request),READ)) return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,sizeof(request));
    int browser=!!find_warp_kmt_handle(request.handle,BROWSER_KMT_ADAPTER);
    if (!browser && !find_warp_kmt_handle(request.handle,WARP_ADAPTER)) return WARP_INVALID_HANDLE;
    if (browser && request.type!=13 && request.type!=56 && request.type!=15 && request.type!=57)
        return WARP_NOT_SUPPORTED;
    uint32_t caps[]={2,0x3200,1};
    const uint32_t adapter_type=browser && __atomic_load_n(&browser_adapter_kind,__ATOMIC_ACQUIRE)==1 ? 1 : 5; /* RenderSupported | SoftwareDevice */
    const uint32_t element_count=1;
    const uint64_t driver_version=warp_kmt_profile();
    const uint64_t guest_memory=__builtin_wasm_memory_size(0)*UINT64_C(65536)-PAGE;
    const uint64_t segment_size[]={0,0,guest_memory/2};
    const uint32_t scheduler_caps[]={0,0,0};
    const uint32_t display_caps=0;
    const uint32_t driver_update_pending=0;
    const uint32_t render_version=3200; /* KMT_DRIVERVERSION_WDDM_3_2 */
    static const uint16_t description[4096]=u"Microsoft Basic Render Driver";
    const uint32_t cross_adapter_tier=0;
    const uint8_t secure_container=0;
    /* UUIDv5 in the DNS namespace for execute.guest.graphics.warp. */
    static const uint16_t adapter_guid[40]=u"{530be70b-23db-57ee-93f0-53b15baa8daa}";
    static const uint16_t name[]=u"d3d10warp.dll";
    const void *data;
    size_t size;
    switch (request.type) {
    case 0: data=caps; size=sizeof(caps); break; /* UMD driver private query */
    case 1: { /* KMTQAITYPE_UMDRIVERNAME */
        uint32_t version;
        if (request.size!=524) return WARP_INVALID_PARAMETER;
        if (!guest_can_access(request.data,request.size,READ|WRITE)) return WARP_ACCESS_VIOLATION;
        guest_read(&version,request.data,4);
        /* The inspected WARP driver supplies the DX9 through DX12 UMDs. */
        if (version>3) return WARP_INVALID_PARAMETER;
        uint16_t driver_name[260]={0};
        for (unsigned i=0;i<sizeof(name)/sizeof(name[0]);i++) driver_name[i]=name[i];
        guest_write(request.data+4,driver_name,sizeof(driver_name));
        return 0;
    }
    case 3: data=segment_size; size=sizeof(segment_size); break; /* GETSEGMENTSIZE */
    case 11: /* CHECKDRIVERUPDATESTATUS: the guest WARP image stays fixed. */
        data=&driver_update_pending; size=sizeof(driver_update_pending); break;
    case 13: /* DRIVERVERSION */
    case 56: /* DRIVERVERSION_RENDER */
        data=&render_version; size=sizeof(render_version); break;
    case 65: /* DRIVER_DESCRIPTION */
    case 66: /* DRIVER_DESCRIPTION_RENDER */
        data=description; size=sizeof(description); break;
    case 15: /* KMTQAITYPE_ADAPTERTYPE */
    case 57: /* KMTQAITYPE_ADAPTERTYPE_RENDER */
        data=&adapter_type; size=sizeof(adapter_type); break;
    case 17: data=scheduler_caps; size=sizeof(scheduler_caps); break; /* WDDM_1_2_CAPS */
    case 18:
        if (!driver_version || driver_version==UINT64_MAX) return WARP_NOT_SUPPORTED;
        data=&driver_version; size=sizeof(driver_version); break;
    case 22: /* WDDM_1_3_CAPS */
    case 24: /* WDDM_2_0_CAPS: no GPU or I/O MMU, or display paths. */
    case 77: /* WDDM_3_0_CAPS: no hardware flip queue or displayability. */
        data=&display_caps; size=sizeof(display_caps); break;
    case 25: { /* KMTQAITYPE_NODEMETADATA */
        struct __attribute__((packed)) {
            uint32_t ordinal,engine;
            uint16_t name[32];
            uint32_t flags;
            uint8_t gpu_mmu,io_mmu;
        } node={.engine=1,.name=u"3DNode00",.io_mmu=1};
        _Static_assert(sizeof(node)==78,"D3DKMT_NODEMETADATA");
        if (request.size!=sizeof(node)) return WARP_INVALID_PARAMETER;
        if (!guest_can_access(request.data,sizeof(node),READ|WRITE)) return WARP_ACCESS_VIOLATION;
        guest_read(&node.ordinal,request.data,4);
        /* The WARP profile has 19 logical nodes on physical adapter zero.
         * A nonzero high word selects a different physical adapter. */
        if (node.ordinal>=19) return WARP_INVALID_PARAMETER;
        static const char hex[]="0123456789ABCDEF";
        node.name[6]=hex[node.ordinal>>4];
        node.name[7]=hex[node.ordinal&15];
        guest_write(request.data,&node,sizeof(node));
        return 0;
    }
    case 27: { /* KMTQAITYPE_XBOX */
        static const uint32_t is_xbox=0;
        data=&is_xbox; size=sizeof(is_xbox); break;
    }
    case 30: data=&element_count; size=sizeof(element_count); break; /* PHYSICALADAPTERCOUNT */
    case 31: { /* KMTQAITYPE_PHYSICALADAPTERDEVICEIDS */
        const uint32_t software_ids[]={0,EXECUTE_WARP_VENDOR_ID,EXECUTE_WARP_DEVICE_ID,0,0,0,3};
        uint32_t index;
        if (request.size!=sizeof(software_ids)) return WARP_INVALID_PARAMETER;
        if (!guest_can_access(request.data,sizeof(software_ids),READ|WRITE)) return WARP_ACCESS_VIOLATION;
        guest_read(&index,request.data,4);
        if (index) return WARP_INVALID_PARAMETER;
        guest_write(request.data,software_ids,sizeof(software_ids));
        return 0;
    }
    case 60: data=adapter_guid; size=sizeof(adapter_guid); break; /* QUERY_ADAPTER_UNIQUE_GUID */
    case 68: data=&secure_container; size=sizeof(secure_container); break; /* PARAVIRTUALIZATION_RENDER */
    case 76: data=&cross_adapter_tier; size=sizeof(cross_adapter_tier); break; /* CROSSADAPTERRESOURCE_SUPPORT */
    default: return WARP_NOT_SUPPORTED;
    }
    if (request.size!=size) return WARP_INVALID_PARAMETER;
    if (!guest_can_access(request.data,size,WRITE)) return WARP_ACCESS_VIOLATION;
    guest_write(request.data,data,size);
    return 0;
}

static int warp_device_name_matches(uint64_t address)
{
    static const uint16_t expected[]=u"" EXECUTE_WARP_DEVICE_NAME;
    if (!address || !guest_can_access(address,sizeof(expected),READ)) return 0;
    uint16_t actual[sizeof(expected)/sizeof(expected[0])];
    guest_read(actual,address,sizeof(actual));
    for (unsigned i=0;i<sizeof(expected)/sizeof(expected[0]);i++) {
        uint16_t x=actual[i], y=expected[i];
        if (x>='A' && x<='Z') x+='a'-'A';
        if (y>='A' && y<='Z') y+='a'-'A';
        if (x!=y) return 0;
    }
    return 1;
}

static uint32_t open_warp_kmt_by_name(uint64_t address)
{
    struct { uint64_t name; uint32_t handle,luid_low,luid_high,pad; } request;
    if (!warp_kmt_profile() || !guest_can_access(address,sizeof(request),READ|WRITE))
        return WARP_INVALID_PARAMETER;
    guest_read(&request,address,sizeof(request));
    if (!warp_device_name_matches(request.name)) return WARP_INVALID_PARAMETER;
    const uint32_t handle=create_warp_kmt_handle(WARP_ADAPTER,0);
    if (!handle) return WARP_NO_MEMORY;
    const uint32_t result[]={handle,EXECUTE_WARP_LUID,0};
    guest_write(address+8,result,sizeof(result));
    return 0;
}

static uint32_t query_warp_kmt_device_state(uint64_t address,uint32_t device)
{
    if (!find_warp_kmt_handle(device,WARP_DEVICE)) return WARP_INVALID_HANDLE;
    if (!guest_can_access(address+4,4,READ) || !guest_can_access(address+8,4,WRITE))
        return WARP_ACCESS_VIOLATION;
    uint32_t type;
    guest_read(&type,address+4,4);
    if (type!=1 && type!=3) return WARP_INVALID_PARAMETER;
    const uint32_t state=type==1; /* Active device, no reset since creation. */
    guest_write(address+8,&state,4);
    return 0;
}

#include "warp-kmt-context.h"
#include "warp-kmt-allocation.h"
#include "warp-kmt-sharing.h"

static uint32_t escape_warp_kmt_device(uint64_t address)
{
    struct {
        uint32_t adapter,device,type,flags;
        uint64_t data;
        uint32_t size,context;
    } request;
    if (!guest_can_access(address,sizeof(request),READ)) return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,sizeof(request));
    if (request.type || request.flags) return WARP_NOT_SUPPORTED;
    struct warp_kmt_handle *device=find_warp_kmt_handle(request.device,WARP_DEVICE);
    if (!device || device->parent!=request.adapter || !find_warp_kmt_handle(request.adapter,WARP_ADAPTER))
        return WARP_INVALID_HANDLE;
    if (request.size!=2*sizeof(uint32_t) && request.size!=4*sizeof(uint32_t) &&
        request.size!=6*sizeof(uint64_t) && request.size!=7*sizeof(uint64_t)) return WARP_INVALID_PARAMETER;
    if (!guest_can_access(request.data,request.size,READ|WRITE)) return WARP_ACCESS_VIOLATION;
    uint32_t command;
    guest_read(&command,request.data,sizeof(command));
    if (command==7)
        return register_warp_context_view(request.device,request.context,request.data,request.size);
    if (request.context) return WARP_NOT_SUPPORTED;
    if (!command && request.size==7*sizeof(uint64_t))
        return confirm_warp_device_view(request.device,request.data);
    if (command==3 && request.size==2*sizeof(uint32_t)) {
        /* The guest implements WARP's revision 2 initialization protocol. */
        const uint32_t revision=2;
        guest_write(request.data+sizeof(command),&revision,sizeof(revision));
    } else if (command==1 && request.size==4*sizeof(uint32_t)) {
        /* The software device uses WARP's logical context node and affinity. */
        const uint32_t context_parameters[]={0,2,1};
        guest_write(request.data+sizeof(command),context_parameters,sizeof(context_parameters));
    } else return WARP_NOT_SUPPORTED;
    return 0;
}

#include "warp-kmt-paging.h"
#include "warp-kmt-fence.h"

static uint32_t dispatch_warp_kmt_locked(unsigned op,uint64_t address)
{
    if (op==WARP_PRESENT) {
        /* AMD64 D3DKMT_PRESENT through PresentHistoryToken.Token.Composition. */
        struct {
            uint32_t context,pad;
            uint64_t window;
            uint32_t source_id,source,destination,colour;
            uint8_t rects[56];
            uint32_t flags,broadcast_count,broadcast[64];
            uint64_t semaphore;
            uint32_t model,size;
            uint64_t binding,token;
        } request;
        _Static_assert(offsetof(__typeof__(request),token)==376,"D3DKMT_PRESENT composition token");
        if (!guest_can_access(address,sizeof(request),READ)) return WARP_ACCESS_VIOLATION;
        guest_read(&request,address,sizeof(request));
        if (request.model!=7 || request.flags!=0x8000 || request.broadcast_count || request.window ||
            request.destination || request.semaphore || request.binding || request.size) return WARP_NOT_SUPPORTED;
        struct warp_kmt_handle *context=find_warp_kmt_handle(request.context,WARP_CONTEXT);
        uint32_t device=context ? context->parent : request.context;
        struct warp_kmt_handle *allocation=warp_device_allocation(device,request.source);
        if (!allocation || request.token>UINT32_MAX) return WARP_INVALID_HANDLE;
        struct warp_kmt_handle *backing=find_warp_kmt_handle(allocation->backing,WARP_BACKING);
        if (!backing) return WARP_INVALID_HANDLE;
        unsigned values[4]={0};
        uint32_t status=process_request(RPC_COMPOSITION_PRESENT,request.token,backing->id,NULL,NULL,values);
        if (status) return status;
        unsigned count=values[2];
        if (!count || count>WARP_KMT_HANDLE_LIMIT) return WARP_INVALID_PARAMETER;
        struct { struct warp_kmt_handle *backing; unsigned binding; } updates[WARP_KMT_HANDLE_LIMIT];
        for (unsigned i=0;i<count;i++) {
            if (i) {
                status=process_request(RPC_COMPOSITION_TOKEN_ENTRY,request.token,i,NULL,NULL,values);
                if (status) return status;
            }
            backing=find_warp_kmt_handle(values[1],WARP_BACKING);
            if (!backing) return WARP_INVALID_HANDLE;
            updates[i].backing=backing;
            updates[i].binding=values[0];
        }
        for (unsigned i=0;i<count;i++) {
            updates[i].backing->presented_binding=updates[i].binding;
            updates[i].backing->submission=context ? context->submission : 0;
        }
        return 0;
    }
    if (op==WARP_ENUM2) return enumerate_warp_kmt_adapters(address);
    if (op==WARP_QUERY) return query_warp_kmt_adapter(address);
    if (op==WARP_OPEN_NAME) return open_warp_kmt_by_name(address);
    if (op==WARP_ESCAPE) return escape_warp_kmt_device(address);
    if (op==WARP_CREATE_PAGING_QUEUE) return create_warp_paging_queue(address);
    if (op==WARP_CREATE_CONTEXT) return create_warp_context(address);
    if (op==WARP_CREATE_ALLOCATION) return create_warp_allocation(address);
    if (op==WARP_CONFIGURE_SHARED_RESOURCE) return configure_warp_resource(address);
    if (op==WARP_SHARE_OBJECTS) return share_warp_resource(address);
    if (op==WARP_QUERY_NT_RESOURCE || op==WARP_OPEN_NT_RESOURCE)
        return access_warp_resource(address,op==WARP_OPEN_NT_RESOURCE);
    if (op==WARP_LOCK_ALLOCATION) return lock_warp_allocation(address);
    if (op==WARP_UNLOCK_ALLOCATION) return unlock_warp_allocation(address);
    if (op==WARP_DESTROY_ALLOCATION) return destroy_warp_allocation(address);
    if (op==WARP_CREATE_MONITORED_FENCE) return create_warp_monitored_fence(address);
    if (op==WARP_WAIT_FENCE) return wait_warp_monitored_fence(address);
    uint32_t input[3];
    if (!guest_can_access(address,4,READ)) return WARP_ACCESS_VIOLATION;
    guest_read(input,address,4);
    uint32_t output_offset;
    unsigned legacy_size=0;
    uint32_t parent;
    enum warp_kmt_kind kind;
    switch (op) {
    case WARP_DISPLAY_MODES:
    case WARP_WAIT_VBLANK:
        return find_warp_kmt_handle(input[0],WARP_ADAPTER) ? WARP_NOT_SUPPORTED : WARP_INVALID_HANDLE;
    case WARP_SET_DISPLAY_MODE:
    case WARP_SET_GAMMA:
        return find_warp_kmt_handle(input[0],WARP_DEVICE) ? WARP_NOT_SUPPORTED : WARP_INVALID_HANDLE;
    case WARP_DEVICE_STATE:
        return query_warp_kmt_device_state(address,input[0]);
    case WARP_SET_CONTEXT_PRIORITY:
    case WARP_GET_CONTEXT_PRIORITY: {
        struct warp_kmt_handle *context=find_warp_kmt_handle(input[0],WARP_CONTEXT);
        if (!context) return WARP_INVALID_HANDLE;
        /* WARP executes synchronously. Retain the scheduling hint per context. */
        int set=op==WARP_SET_CONTEXT_PRIORITY;
        if (!guest_can_access(address+4,4,set ? READ : WRITE)) return WARP_ACCESS_VIOLATION;
        if (set) guest_read(&context->priority,address+4,4);
        else guest_write(address+4,&context->priority,4);
        return 0;
    }
    case WARP_QUEUED_LIMIT: {
        struct { uint32_t device,type,limit; } request;
        if (!guest_can_access(address,sizeof(request),READ)) return WARP_ACCESS_VIOLATION;
        guest_read(&request,address,sizeof(request));
        struct warp_kmt_handle *device=find_warp_kmt_handle(request.device,WARP_DEVICE);
        if (!device) return WARP_INVALID_HANDLE;
        /* WARP completes submissions synchronously. Keep the presentation
         * limit per device for callers that query or restore it. */
        if (request.type==1) {
            if (!request.limit || request.limit>16) return WARP_INVALID_PARAMETER;
            device->queued_limit=request.limit;
        } else if (request.type==2) {
            if (!guest_can_access(address+8,4,WRITE)) return WARP_ACCESS_VIOLATION;
            request.limit=device->queued_limit ? device->queued_limit : 3;
            guest_write(address+8,&request.limit,4);
        } else return WARP_INVALID_PARAMETER;
        return 0;
    }
    case WARP_SET_VIDPN_OWNER: {
        struct { uint32_t device,pad; uint64_t types,sources; uint32_t count; } request;
        if (!guest_can_access(address,sizeof(request),READ)) return WARP_ACCESS_VIOLATION;
        guest_read(&request,address,sizeof(request));
        if (!request.device || (request.count && (!request.types || !request.sources)))
            return WARP_INVALID_PARAMETER;
        if (!find_warp_kmt_handle(request.device,WARP_DEVICE)) return WARP_INVALID_HANDLE;
        /* Clearing the ownership list is valid for a render-only device. */
        return request.count ? WARP_NOT_SUPPORTED : 0;
    }
    case WARP_CLOSE:
    case WARP_DESTROY_DEVICE:
    case WARP_DESTROY_PAGING_QUEUE:
    case WARP_DESTROY_MONITORED_FENCE:
    case WARP_DESTROY_CONTEXT: {
        kind=op==WARP_CLOSE ? WARP_ADAPTER : op==WARP_DESTROY_DEVICE ? WARP_DEVICE :
             op==WARP_DESTROY_PAGING_QUEUE ? WARP_PAGING_QUEUE :
             op==WARP_DESTROY_MONITORED_FENCE ? WARP_MONITORED_FENCE : WARP_CONTEXT;
        struct warp_kmt_handle *object=find_warp_kmt_handle(input[0],kind);
        if (!object && op==WARP_CLOSE) object=find_warp_kmt_handle(input[0],BROWSER_KMT_ADAPTER);
        if (!object) return WARP_INVALID_HANDLE;
        close_warp_kmt_handle(object);
        return 0;
    }
    case WARP_OPEN:
        if (!guest_can_access(address,offsetof(struct execute_warp_open_adapter,handle),READ))
            return WARP_ACCESS_VIOLATION;
        guest_read(input,address,offsetof(struct execute_warp_open_adapter,handle));
        if (input[1]) return WARP_INVALID_PARAMETER;
        if (input[0]==1 && __atomic_load_n(&browser_adapter_kind,__ATOMIC_ACQUIRE))
            kind=BROWSER_KMT_ADAPTER;
        else if (warp_kmt_profile() && input[0]==EXECUTE_WARP_LUID) kind=WARP_ADAPTER;
        else return WARP_INVALID_PARAMETER;
        output_offset=offsetof(struct execute_warp_open_adapter,handle);
        parent=0;
        break;
    case WARP_CREATE_DEVICE: {
        struct {
            uint32_t adapter,pad,flags,device;
            uint8_t legacy[48];
        } request;
        if (!guest_can_access(address,sizeof(request),READ|WRITE)) return WARP_ACCESS_VIOLATION;
        guest_read(&request,address,16);
        if (!find_warp_kmt_handle(request.adapter,WARP_ADAPTER)) return WARP_INVALID_HANDLE;
        if (request.flags & ~6u) return WARP_NOT_SUPPORTED;
        legacy_size=sizeof(request.legacy);
        output_offset=12; parent=request.adapter; kind=WARP_DEVICE;
        break;
    }
    default: return WARP_NOT_SUPPORTED;
    }
    if (!guest_can_access(address+output_offset,4,WRITE)) return WARP_ACCESS_VIOLATION;
    const uint32_t handle=create_warp_kmt_handle(kind,parent);
    if (!handle) return WARP_NO_MEMORY;
    if (legacy_size) {
        static const uint8_t absent_legacy_buffers[48];
        guest_write(address+16,absent_legacy_buffers,legacy_size);
    }
    guest_write(address+output_offset,&handle,4);
    return 0;
}

#include "warp-kmt-submit.h"

static uint32_t dispatch_warp_kmt(unsigned op,uint64_t address)
{
    if (op==WARP_SUBMIT_COMMAND) return submit_warp_command(address);
    if (op==WARP_SIGNAL_FENCE) return signal_warp_fence(address);
    begin_mapping();
    uint32_t status=dispatch_warp_kmt_locked(op,address);
    if (op==WARP_DESTROY_ALLOCATION || op==WARP_DESTROY_DEVICE || op==WARP_CLOSE)
        collect_warp_backings();
    end_mapping();
    return status;
}
