/* SPDX-License-Identifier: GPL-2.0-or-later */

/* A software device starts with no paging work pending. Reserve a read-only
 * CPU mapping for the queue's monitored fence, owned by the queue handle. */
static uint32_t create_warp_paging_queue(uint64_t address)
{
    struct {
        uint32_t device;
        int32_t priority;
        uint32_t queue,fence;
        uintptr_t fence_address;
        uint32_t physical_adapter,pad;
    } request;
    _Static_assert(sizeof(request)==32,"AMD64 D3DKMT_CREATEPAGINGQUEUE");
    if (!guest_can_access(address,sizeof(request),READ|WRITE)) return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,sizeof(request));
    if (!find_warp_kmt_handle(request.device,WARP_DEVICE)) return WARP_INVALID_HANDLE;
    if (request.physical_adapter || request.priority < -1 || request.priority > 1)
        return WARP_INVALID_PARAMETER;

    request.queue=create_warp_kmt_handle(WARP_PAGING_QUEUE,request.device);
    if (!request.queue) return WARP_NO_MEMORY;
    struct warp_kmt_handle *queue=find_warp_kmt_handle(request.queue,WARP_PAGING_QUEUE);
    request.fence=create_warp_kmt_handle(WARP_FENCE,request.queue);
    if (!request.fence) {
        close_warp_kmt_handle(queue);
        return WARP_NO_MEMORY;
    }
    queue->fence_address=request.fence_address=map_guest_data_view(PAGE,0);
    if (!request.fence_address) {
        close_warp_kmt_handle(queue);
        return WARP_NO_MEMORY;
    }
    queue->priority=request.priority;
    __atomic_store_n((uint64_t *)vm_host(request.fence_address),0,__ATOMIC_RELEASE);
    guest_write(address+8,&request.queue,16);
    return 0;
}
