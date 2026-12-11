/* SPDX-License-Identifier: GPL-2.0-or-later */

static uint32_t create_warp_context(uint64_t address)
{
    struct {
        uint32_t device,node,affinity,flags;
        uint64_t driver_data;
        uint32_t driver_size,client_hint,context,pad;
    } request;
    if (!guest_can_access(address,sizeof(request),READ) || !guest_can_access(address+32,4,WRITE))
        return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,sizeof(request));
    if (!find_warp_kmt_handle(request.device,WARP_DEVICE)) return WARP_INVALID_HANDLE;
    enum { DX11_CLIENT=11, GLON12_CLIENT=16 };
    if (request.flags || request.affinity!=1 || request.node>=64 ||
        (request.client_hint!=DX11_CLIENT && request.client_hint!=GLON12_CLIENT) ||
        request.driver_size>PAGE) return WARP_NOT_SUPPORTED;
    if (request.driver_size && !guest_can_access(request.driver_data,request.driver_size,READ))
        return WARP_ACCESS_VIOLATION;

    uint64_t outputs[2];
    const int shared=request.client_hint==DX11_CLIENT;
    if (shared) {
        /* Native WARP supplies pointers to its CPU address and byte-count
         * slots in the DX11 private context data. */
        if (request.driver_size!=sizeof(outputs)) return WARP_NOT_SUPPORTED;
        guest_read(outputs,request.driver_data,sizeof(outputs));
        for (unsigned i=0;i<2;i++)
            if (!guest_can_access(outputs[i],8,READ|WRITE)) return WARP_ACCESS_VIOLATION;
        uint64_t current[2];
        guest_read(current,outputs[0],8);
        guest_read(current+1,outputs[1],8);
        if (current[0] || current[1]!=8) return WARP_INVALID_PARAMETER;
    }
    request.context=create_warp_kmt_handle(WARP_CONTEXT,request.device);
    if (!request.context) return WARP_NO_MEMORY;
    if (shared) {
        struct warp_kmt_handle *context=find_warp_kmt_handle(request.context,WARP_CONTEXT);
        const uint64_t bytes=PAGE;
        context->view_address=map_guest_data_view(bytes,1);
        if (!context->view_address) {
            close_warp_kmt_handle(context);
            return WARP_NO_MEMORY;
        }
        guest_write(outputs[0],&context->view_address,8);
        guest_write(outputs[1],&bytes,8);
    }
    guest_write(address+32,&request.context,4);
    return 0;
}

/* Command 0 follows the per-context registration. There is no context
 * handle in this escape. Identify its owner by the registered CPU view. */
static uint32_t confirm_warp_device_view(uint32_t device,uintptr_t address)
{
    struct {
        uint32_t command,flags;
        uint64_t cookie,base;
        uint32_t bytes,confirmed;
        uint64_t reserved[3];
    } request;
    _Static_assert(sizeof(request)==56,"AMD64 WARP device view");
    guest_read(&request,address,sizeof(request));
    if (request.flags || !request.cookie || !request.base || request.bytes!=PAGE ||
        request.reserved[0] || request.reserved[1] || request.reserved[2])
        return WARP_INVALID_PARAMETER;
    for (unsigned i=0;i<sizeof(warp_kmt_handles)/sizeof(warp_kmt_handles[0]);++i) {
        const struct warp_kmt_handle *context=&warp_kmt_handles[i];
        if (!context->id || context->kind!=WARP_CONTEXT || context->parent!=device ||
            context->view_address!=request.base || !context->client_cookie) continue;
        if (!guest_can_access(request.base,PAGE,READ|WRITE)) return WARP_ACCESS_VIOLATION;
        const uint32_t confirmed=1;
        guest_write(address+offsetof(typeof(request),confirmed),&confirmed,sizeof(confirmed));
        return 0;
    }
    return WARP_INVALID_PARAMETER;
}

static uint32_t register_warp_context_view(uint32_t device,uint32_t handle,uintptr_t address,uint32_t size)
{
    struct {
        uint32_t command,flags;
        uint64_t cookie,base;
        uint32_t bytes,reserved[3],allocation_bytes,flags_out;
    } request;
    _Static_assert(sizeof(request)==48,"AMD64 WARP context view registration");
    if (size!=sizeof(request)) return WARP_INVALID_PARAMETER;
    struct warp_kmt_handle *context=find_warp_kmt_handle(handle,WARP_CONTEXT);
    if (!context || context->parent!=device) return WARP_INVALID_HANDLE;
    guest_read(&request,address,sizeof(request));
    /* Bind the guest driver cookie to the software context's own view.
     * The cookie is opaque, and no guest pointer is executed by KMT. */
    if (!context->view_address || request.base!=context->view_address || request.bytes!=PAGE ||
        !request.cookie || request.flags || request.reserved[0] || request.reserved[1] || request.reserved[2])
        return WARP_INVALID_PARAMETER;
    if (!guest_can_access(request.base,request.bytes,READ|WRITE)) return WARP_ACCESS_VIOLATION;
    if (context->client_cookie && context->client_cookie!=request.cookie) return WARP_INVALID_PARAMETER;
    context->client_cookie=request.cookie;
    const uint32_t result[]={PAGE,0};
    guest_write(address+offsetof(typeof(request),allocation_bytes),result,sizeof(result));
    return 0;
}
