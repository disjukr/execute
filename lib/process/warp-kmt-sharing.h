/* SPDX-License-Identifier: GPL-2.0-or-later */

/* NT handles live in the Wine server. Only the process that owns the WARP
 * memory can resolve their opaque backing IDs. No guest pointer crosses RPC.
 * All operations here hold the mapping lock, including the nonblocking RPCs. */
static unsigned warp_waiting_for_close;

static void collect_warp_backings(void)
{
    const unsigned count=sizeof(warp_kmt_handles)/sizeof(*warp_kmt_handles);
    unsigned pending=0;
    for (unsigned i=0;i<count;i++) {
        struct warp_kmt_handle *backing=&warp_kmt_handles[i];
        if (!backing->id || backing->kind!=WARP_BACKING) continue;
        unsigned j=0;
        while (j<count && (!warp_kmt_handles[j].id || warp_kmt_handles[j].backing!=backing->id)) ++j;
        if (j<count) continue;
        unsigned values[4]={0};
        if (!process_request(RPC_WARP_RESOURCE_LIVE,backing->id,0,NULL,NULL,values) && !values[0])
            close_warp_kmt_handle(backing);
        else pending=1;
    }
    __atomic_store_n(&warp_waiting_for_close,pending,__ATOMIC_RELEASE);
}

static struct warp_kmt_handle *warp_resource_allocation(uint32_t id)
{
    for (unsigned i=0;i<sizeof(warp_kmt_handles)/sizeof(*warp_kmt_handles);i++) {
        struct warp_kmt_handle *h=&warp_kmt_handles[i];
        if (h->id && h->kind==WARP_ALLOCATION && h->parent==id) return h;
    }
    return NULL;
}

static uint32_t configure_warp_resource(uint64_t address)
{
    struct {
        uint32_t device,resource;
        uint8_t dwm,pad[7];
        uint64_t process;
        uint8_t allow,pad2[7];
    } request;
    _Static_assert(sizeof(request)==32,"AMD64 D3DKMT_CONFIGURESHAREDRESOURCE");
    if (!guest_can_access(address,sizeof(request),READ)) return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,sizeof(request));
    struct warp_kmt_handle *resource=find_warp_kmt_handle(request.resource,WARP_RESOURCE);
    if (!resource || resource->parent!=request.device) return WARP_INVALID_HANDLE;
    /* The guest compositor is local. Never grant another process access. */
    if (!request.dwm || request.process) return WARP_NOT_SUPPORTED;
    struct warp_kmt_handle *h=warp_resource_allocation(request.resource);
    if (h && h->backing) h=find_warp_kmt_handle(h->backing,WARP_BACKING);
    if (!h) return WARP_INVALID_HANDLE;
    h->dwm_access=!!request.allow;
    return 0;
}

static uint32_t share_warp_resource(uint64_t count)
{
    uint64_t handles=regs.gpr[2],attr=regs.gpr[8],out=stack_argument(40);
    if ((uint32_t)count!=1) return WARP_NOT_SUPPORTED;
    if (!guest_can_access(handles,4,READ) || !guest_can_access(out,8,WRITE)) return WARP_ACCESS_VIOLATION;
    if (attr) {
        struct { uint32_t size,pad; uint64_t root,name; uint32_t flags,pad2; uint64_t security,qos; } a;
        if (!guest_can_access(attr,sizeof(a),READ)) return WARP_ACCESS_VIOLATION;
        guest_read(&a,attr,sizeof(a));
        if (a.size!=sizeof(a) || a.root || a.name || a.flags || a.security || a.qos)
            return WARP_NOT_SUPPORTED;
    }
    uint32_t id;
    guest_read(&id,handles,4);
    struct warp_kmt_handle *resource=find_warp_kmt_handle(id,WARP_RESOURCE);
    if (!resource) return WARP_INVALID_HANDLE;
    struct warp_kmt_handle *allocation=warp_resource_allocation(id);
    if (!allocation) return WARP_INVALID_HANDLE;
    uint32_t key=allocation->backing;
    if (!key) {
        collect_warp_backings();
        key=create_warp_kmt_handle(WARP_BACKING,0);
        if (!key) return WARP_NO_MEMORY;
    }
    struct warp_kmt_handle *backing=find_warp_kmt_handle(key,WARP_BACKING);
    if (!backing) return WARP_INVALID_HANDLE;
    unsigned values[4]={0};
    uint32_t status=process_request(RPC_WARP_SHARE_RESOURCE,key,regs.gpr[9],NULL,NULL,values);
    if (status) {
        if (!allocation->backing) close_warp_kmt_handle(backing);
        return status;
    }
    if (!allocation->backing) {
        backing->dwm_access=allocation->dwm_access;
        backing->view_address=allocation->view_address;
        backing->allocation_bytes=allocation->allocation_bytes;
        __builtin_memcpy(backing->runtime_data,resource->runtime_data,sizeof(backing->runtime_data));
        __builtin_memcpy(backing->allocation_data,resource->allocation_data,sizeof(backing->allocation_data));
        allocation->backing=key;
    }
    uint64_t handle=values[0];
    guest_write(out,&handle,sizeof(handle));
    return 0;
}

static uint32_t access_warp_resource(uint64_t address,int open)
{
    struct query {
        uint32_t device,pad;
        uint64_t handle,runtime;
        uint32_t runtime_size,total_size,resource_size,count;
    } q;
    struct request {
        uint32_t device,pad;
        uint64_t handle;
        uint32_t count,pad2;
        uint64_t info;
        uint32_t runtime_size,pad3;
        uint64_t runtime;
        uint32_t resource_size,pad4;
        uint64_t resource_data;
        uint32_t total_size,pad5;
        uint64_t total_data;
        uint32_t resource,mutex;
        uint64_t mutex_data;
        uint32_t mutex_size,sync;
    } r;
    struct { uint32_t allocation,pad; uint64_t data; uint32_t size,pad2; uint64_t gpu,reserved[6]; } info={0};
    _Static_assert(sizeof(q)==40 && sizeof(r)==104 && sizeof(info)==80,"AMD64 WARP NT resource ABI");
    if (!guest_can_access(address,open ? sizeof(r) : sizeof(q),READ|WRITE)) return WARP_ACCESS_VIOLATION;
    if (open) {
        guest_read(&r,address,sizeof(r));
        q.device=r.device;
        q.handle=r.handle;
        q.runtime=r.runtime;
        q.runtime_size=r.runtime_size;
    } else guest_read(&q,address,sizeof(q));
    if (!find_warp_kmt_handle(q.device,WARP_DEVICE) || q.handle>UINT32_MAX) return WARP_INVALID_HANDLE;
    unsigned values[4]={0};
    uint32_t status=process_request(RPC_WARP_QUERY_RESOURCE,q.handle,0,NULL,NULL,values);
    if (status) return status;
    struct warp_kmt_handle *backing=find_warp_kmt_handle(values[0],WARP_BACKING);
    if (!backing) return WARP_INVALID_HANDLE;
    if (open || q.runtime) {
        if (q.runtime_size<sizeof(backing->runtime_data)) return WARP_BUFFER_TOO_SMALL;
        if (!guest_can_access(q.runtime,sizeof(backing->runtime_data),WRITE)) return WARP_ACCESS_VIOLATION;
    }
    if (!open) {
        q.count=1;
        q.runtime_size=sizeof(backing->runtime_data);
        q.total_size=sizeof(backing->allocation_data);
        q.resource_size=0;
        if (q.runtime) guest_write(q.runtime,backing->runtime_data,q.runtime_size);
        guest_write(address,&q,sizeof(q));
        return 0;
    }
    if (r.count!=1 || r.mutex_size) return WARP_NOT_SUPPORTED;
    if (r.total_size<sizeof(backing->allocation_data)) return WARP_BUFFER_TOO_SMALL;
    if (!guest_can_access(r.info,sizeof(info),WRITE) ||
        !guest_can_access(r.total_data,sizeof(backing->allocation_data),WRITE)) return WARP_ACCESS_VIOLATION;
    r.resource=create_warp_kmt_handle(WARP_RESOURCE,q.device);
    if (!r.resource) return WARP_NO_MEMORY;
    info.allocation=create_warp_kmt_handle(WARP_ALLOCATION,r.resource);
    if (!info.allocation) {
        close_warp_kmt_handle(find_warp_kmt_handle(r.resource,WARP_RESOURCE));
        return WARP_NO_MEMORY;
    }
    struct warp_kmt_handle *allocation=find_warp_kmt_handle(info.allocation,WARP_ALLOCATION);
    allocation->backing=backing->id;
    allocation->view_address=backing->view_address;
    allocation->allocation_bytes=backing->allocation_bytes;
    r.mutex=r.sync=0;
    info.data=r.total_data;
    info.size=sizeof(backing->allocation_data);
    guest_write(r.runtime,backing->runtime_data,sizeof(backing->runtime_data));
    guest_write(r.total_data,backing->allocation_data,info.size);
    guest_write(r.info,&info,sizeof(info));
    guest_write(address,&r,sizeof(r));
    return 0;
}
