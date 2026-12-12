/* SPDX-License-Identifier: GPL-2.0-or-later */

static uint32_t create_warp_monitored_fence(uintptr_t address)
{
    struct warp_fence_request {
        uint32_t device,pad,type,flags;
        uint64_t initial_value,cpu_address,gpu_address;
        uint32_t affinity,reserved[9],shared_handle,alignment,fence;
    } request;
    _Static_assert(offsetof(struct warp_fence_request,fence)==88,
                   "AMD64 D3DKMT_CREATESYNCHRONIZATIONOBJECT2");
    if (!guest_can_access(address,offsetof(struct warp_fence_request,flags),READ))
        return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,offsetof(struct warp_fence_request,flags));
    if (request.type!=5) return WARP_NOT_SUPPORTED; /* D3DDDI_MONITORED_FENCE */
    if (!guest_can_access(address,sizeof(request),READ|WRITE)) return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,sizeof(request));
    if (!find_warp_kmt_handle(request.device,WARP_DEVICE)) return WARP_INVALID_HANDLE;
    if (request.flags || request.affinity>1) return WARP_NOT_SUPPORTED;
    request.fence=create_warp_kmt_handle(WARP_MONITORED_FENCE,request.device);
    if (!request.fence) return WARP_NO_MEMORY;
    struct warp_kmt_handle *fence=find_warp_kmt_handle(request.fence,WARP_MONITORED_FENCE);
    fence->view_address=map_guest_data_view(PAGE,0);
    if (!fence->view_address) {
        close_warp_kmt_handle(fence);
        return WARP_NO_MEMORY;
    }
    __atomic_store_n((uint64_t *)vm_host(fence->view_address),request.initial_value,__ATOMIC_RELEASE);
    request.cpu_address=fence->view_address;
    request.gpu_address=0; /* Software WARP consumes the CPU view. */
    request.shared_handle=0;
    guest_write(address+offsetof(struct warp_fence_request,cpu_address),&request.cpu_address,16);
    guest_write(address+offsetof(struct warp_fence_request,shared_handle),&request.shared_handle,4);
    guest_write(address+offsetof(struct warp_fence_request,fence),&request.fence,4);
    return 0;
}

static uint32_t wait_warp_monitored_fence(uintptr_t address)
{
    struct {
        uint32_t device,count;
        uintptr_t handles,values,async_event;
        uint32_t flags,pad;
    } request;
    if (!guest_can_access(address,sizeof(request),READ)) return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,sizeof(request));
    if (request.flags || request.async_event || request.count!=1) return WARP_NOT_SUPPORTED;
    if (!guest_can_access(request.handles,4,READ) || !guest_can_access(request.values,8,READ))
        return WARP_ACCESS_VIOLATION;
    uint32_t handle;
    uint64_t goal;
    guest_read(&handle,request.handles,4);
    guest_read(&goal,request.values,8);
    struct warp_kmt_handle *fence=find_warp_kmt_handle(handle,WARP_MONITORED_FENCE);
    if (!fence || fence->parent!=request.device) return WARP_INVALID_HANDLE;
    const uint64_t value=__atomic_load_n((uint64_t *)vm_host(fence->view_address),__ATOMIC_ACQUIRE);
    /* The supported software submission path completes its work synchronously. */
    return value>=goal ? 0 : WARP_NOT_SUPPORTED;
}

static uint32_t read_warp_signal(uintptr_t address,uint32_t *event,uint32_t *submission)
{
    struct {
        uint32_t count,pad;
        uintptr_t handles;
        uint32_t flags,context_count;
        uintptr_t contexts,values;
        uint64_t reserved[7];
    } request;
    if (!guest_can_access(address,sizeof(request),READ)) return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,sizeof(request));
    if (request.flags==2 && !request.count && request.context_count==1) {
        /* EnqueueCpuEvent uses the union's event handle instead of a value array. */
        if (!request.values || request.values>UINT32_MAX) return WARP_INVALID_HANDLE;
        if (!guest_can_access(request.contexts,4,READ)) return WARP_ACCESS_VIOLATION;
        uint32_t id;
        guest_read(&id,request.contexts,4);
        struct warp_kmt_handle *context=find_warp_kmt_handle(id,WARP_CONTEXT);
        if (!context) return WARP_INVALID_HANDLE;
        *event=request.values;
        *submission=context->submission;
        return 0;
    }
    if (request.flags || request.context_count!=1 || request.count!=1) return WARP_NOT_SUPPORTED;
    if (!guest_can_access(request.handles,4,READ) || !guest_can_access(request.contexts,4,READ) ||
        !guest_can_access(request.values,8,READ)) return WARP_ACCESS_VIOLATION;
    uint32_t handle,context_handle;
    uint64_t goal;
    guest_read(&handle,request.handles,4);
    guest_read(&context_handle,request.contexts,4);
    guest_read(&goal,request.values,8);
    struct warp_kmt_handle *fence=find_warp_kmt_handle(handle,WARP_MONITORED_FENCE);
    struct warp_kmt_handle *context=find_warp_kmt_handle(context_handle,WARP_CONTEXT);
    if (!fence || !context || fence->parent!=context->parent) return WARP_INVALID_HANDLE;
    uint64_t *value=(uint64_t *)vm_host(fence->view_address);
    if (goal<__atomic_load_n(value,__ATOMIC_RELAXED)) return WARP_INVALID_PARAMETER;
    __atomic_store_n(value,goal,__ATOMIC_RELEASE);
    return 0;
}

static uint32_t signal_warp_fence(uintptr_t address)
{
    uint32_t event=0,submission=0,values[4]={0};
    begin_mapping();
    uint32_t status=read_warp_signal(address,&event,&submission);
    end_mapping();
    if (status || !event) return status;
    return process_request(RPC_WARP_ENQUEUE_CPU_EVENT,event,submission,NULL,NULL,values);
}
