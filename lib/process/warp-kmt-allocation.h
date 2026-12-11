/* SPDX-License-Identifier: GPL-2.0-or-later */

static uint32_t create_warp_allocation(uint64_t address)
{
    struct {
        uint32_t device,resource,share,pad;
        uint64_t runtime_data;
        uint32_t runtime_size,pad2;
        uint64_t driver_data;
        uint32_t driver_size,count;
        uint64_t allocation_info;
        uint32_t flags,pad3;
        uint64_t runtime_resource;
    } request;
    struct {
        uint32_t handle,pad;
        uint64_t system_memory,private_data;
        uint32_t private_size,source,flags,pad2;
    } info;
    struct {
        uint32_t kind,width,height,depth,format,row_bytes,allocation_bytes;
        uint32_t metadata[17];
    } description;
    _Static_assert(sizeof(request)==72 && sizeof(info)==40 && sizeof(description)==96,
                   "AMD64 WARP allocation descriptors");

    if (!guest_can_access(address,sizeof(request),READ|WRITE)) return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,sizeof(request));
    if (!find_warp_kmt_handle(request.device,WARP_DEVICE)) return WARP_INVALID_HANDLE;
    if (request.resource || request.share || request.runtime_data || request.runtime_size ||
        request.driver_data || request.driver_size || request.count!=1 || request.flags)
        return WARP_NOT_SUPPORTED;
    if (!guest_can_access(request.allocation_info,sizeof(info),READ) ||
        !guest_can_access(request.allocation_info,4,WRITE)) return WARP_ACCESS_VIOLATION;
    guest_read(&info,request.allocation_info,sizeof(info));
    if (info.system_memory || info.source || info.flags || info.private_size!=sizeof(description))
        return WARP_NOT_SUPPORTED;
    if (!guest_can_access(info.private_data,sizeof(description),READ)) return WARP_ACCESS_VIOLATION;
    guest_read(&description,info.private_data,sizeof(description));
    if (description.kind!=1 && description.kind!=3) return WARP_NOT_SUPPORTED;
    if (!description.width || !description.height || !description.depth || !description.row_bytes ||
        !description.allocation_bytes || description.height>description.allocation_bytes/description.row_bytes ||
        description.depth>description.allocation_bytes/description.row_bytes/description.height)
        return WARP_INVALID_PARAMETER;
    if (description.kind==1 && (description.format || description.width!=description.row_bytes))
        return WARP_NOT_SUPPORTED;

    const uint32_t id=create_warp_kmt_handle(WARP_ALLOCATION,request.device);
    if (!id) return WARP_NO_MEMORY;
    struct warp_kmt_handle *allocation=find_warp_kmt_handle(id,WARP_ALLOCATION);
    const size_t size=((size_t)description.allocation_bytes+PAGE-1)&~(size_t)(PAGE-1);
    allocation->view_address=map_guest_data_view(size,1);
    if (!allocation->view_address) {
        close_warp_kmt_handle(allocation);
        return WARP_NO_MEMORY;
    }
    allocation->allocation_bytes=description.allocation_bytes;
    const uint32_t zeroed=0x4000; /* D3DKMT_CREATEALLOCATIONFLAGS.Zeroed */
    guest_write(address+offsetof(typeof(request),flags),&zeroed,sizeof(zeroed));
    guest_write(request.allocation_info,&id,sizeof(id));
    return 0;
}

static uint32_t lock_warp_allocation(uint64_t address)
{
    struct {
        uint32_t device,allocation,private_data,page_count;
        uint64_t pages,data;
        uint32_t flags,pad;
        uint64_t gpu_address;
    } request;
    _Static_assert(sizeof(request)==48,"AMD64 D3DKMT_LOCK");
    if (!guest_can_access(address,sizeof(request),READ|WRITE)) return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,sizeof(request));
    struct warp_kmt_handle *allocation=find_warp_kmt_handle(request.allocation,WARP_ALLOCATION);
    if (!allocation || allocation->parent!=request.device) return WARP_INVALID_HANDLE;
    if (request.private_data || request.page_count || request.pages || (request.flags&~0xcu))
        return WARP_NOT_SUPPORTED;
    if (allocation->locks==UINT32_MAX) return WARP_INVALID_PARAMETER;
    if (!guest_can_access(allocation->view_address,allocation->allocation_bytes,READ|WRITE))
        return WARP_ACCESS_VIOLATION;
    ++allocation->locks;
    const uint64_t gpu_address=0;
    guest_write(address+offsetof(typeof(request),data),&allocation->view_address,8);
    guest_write(address+offsetof(typeof(request),gpu_address),&gpu_address,8);
    return 0;
}

static uint32_t unlock_warp_allocation(uint64_t address)
{
    struct { uint32_t device,count; uint64_t allocations; } request;
    if (!guest_can_access(address,sizeof(request),READ)) return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,sizeof(request));
    if (request.count!=1) return WARP_NOT_SUPPORTED;
    if (!guest_can_access(request.allocations,4,READ)) return WARP_ACCESS_VIOLATION;
    uint32_t id;
    guest_read(&id,request.allocations,4);
    struct warp_kmt_handle *allocation=find_warp_kmt_handle(id,WARP_ALLOCATION);
    if (!allocation || allocation->parent!=request.device) return WARP_INVALID_HANDLE;
    if (!allocation->locks) return WARP_INVALID_PARAMETER;
    --allocation->locks;
    return 0;
}

static uint32_t destroy_warp_allocation(uint64_t address)
{
    struct { uint32_t device,resource; uint64_t allocations; uint32_t count,flags; } request;
    if (!guest_can_access(address,sizeof(request),READ)) return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,sizeof(request));
    if (request.resource || request.count!=1 || (request.flags&~3u)) return WARP_NOT_SUPPORTED;
    if (!guest_can_access(request.allocations,4,READ)) return WARP_ACCESS_VIOLATION;
    uint32_t id;
    guest_read(&id,request.allocations,4);
    struct warp_kmt_handle *allocation=find_warp_kmt_handle(id,WARP_ALLOCATION);
    if (!allocation || allocation->parent!=request.device) return WARP_INVALID_HANDLE;
    if (allocation->locks) return WARP_INVALID_PARAMETER;
    close_warp_kmt_handle(allocation);
    return 0;
}
