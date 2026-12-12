/* SPDX-License-Identifier: GPL-2.0-or-later */

struct warp_submit_command {
    uint64_t commands;
    uint32_t length, flags;
    uint64_t present_token;
    uint32_t context_count, contexts[64];
    uint64_t private_data;
    uint32_t private_size, primary_count, primaries[16], history_count;
    uint64_t history;
};
_Static_assert(sizeof(struct warp_submit_command)==384, "AMD64 D3DKMT_SUBMITCOMMAND size");
_Static_assert(offsetof(struct warp_submit_command,private_data)==288, "AMD64 D3DKMT_SUBMITCOMMAND private data");

struct warp_submit_sync {
    uint64_t reserved[35];
    uint32_t tag, size;
    uint64_t wait_event, event;
};
_Static_assert(sizeof(struct warp_submit_sync)==0x130, "WARP SYNC submission size");

static uint32_t read_warp_submit_events(uint64_t address,uint32_t *event,uint32_t *start,uint32_t *id)
{
    struct warp_submit_command request;
    struct warp_submit_sync sync;
    if (!guest_can_access(address,sizeof(request),READ)) return WARP_ACCESS_VIOLATION;
    guest_read(&request,address,sizeof(request));
    if (!request.context_count || request.context_count>sizeof(request.contexts)/sizeof(request.contexts[0]))
        return WARP_INVALID_PARAMETER;
    if (request.flags || request.present_token || request.context_count!=1 ||
        request.primary_count || request.history_count || request.length!=PAGE ||
        request.private_size!=sizeof(sync) || (request.commands & (PAGE-1)))
        return WARP_NOT_SUPPORTED;

    const struct warp_kmt_handle *context=find_warp_kmt_handle(request.contexts[0],WARP_CONTEXT);
    if (!context || !find_warp_kmt_handle(context->parent,WARP_DEVICE))
        return WARP_INVALID_HANDLE;
    if (!context->client_cookie) return WARP_NOT_SUPPORTED;
    if (!guest_can_access(request.private_data,sizeof(sync),READ) ||
        !guest_can_access(request.commands,PAGE,READ)) return WARP_ACCESS_VIOLATION;

    guest_read(&sync,request.private_data,sizeof(sync));
    /* Little-endian fourcc SYNC. The UMD optionally waits for permission
     * to start its CPU work, then signals the separate completion event. */
    if (sync.tag!=0x434e5953 || sync.size!=0x18)
        return WARP_NOT_SUPPORTED;
    for (unsigned i=0;i<sizeof(sync.reserved)/sizeof(sync.reserved[0]);i++)
        if (sync.reserved[i]) return WARP_NOT_SUPPORTED;
    if (!sync.event || sync.event>UINT32_MAX || sync.wait_event>UINT32_MAX)
        return WARP_INVALID_HANDLE;

    uint64_t commands[32];
    for (unsigned offset=0;offset<PAGE;offset+=sizeof(commands)) {
        guest_read(commands,request.commands+offset,sizeof(commands));
        for (unsigned i=0;i<sizeof(commands)/sizeof(commands[0]);i++)
            if (commands[i]) return WARP_NOT_SUPPORTED;
    }
    *event=sync.event;
    *id=context->id;
    *start=sync.wait_event;
    return 0;
}

static uint32_t submit_warp_command(uint64_t address)
{
    uint32_t event,start,id,values[4]={0};
    begin_mapping();
    uint32_t status=read_warp_submit_events(address,&event,&start,&id);
    end_mapping();
    if (status) return status;

    /* No GPU work precedes the software batch in this empty command page. */
    status=process_request(RPC_WARP_VALIDATE_SUBMIT_EVENT,event,start,NULL,NULL,values);
    if (!status) {
        begin_mapping();
        struct warp_kmt_handle *context=find_warp_kmt_handle(id,WARP_CONTEXT);
        if (context && context->submission<values[0]) context->submission=values[0];
        end_mapping();
    }
    return status;
}
