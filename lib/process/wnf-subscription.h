/* Rtl WNF subscriptions for the immutable state views in wnf-query.h. */
struct guest_wnf_subscription {
    struct guest_wnf_subscription *next;
    const struct guest_wnf_state *state;
    uint64_t handle;
    uintptr_t callback,context;
};

static struct guest_wnf_subscription *guest_wnf_subscriptions;
static uint32_t guest_wnf_serial;

static uint32_t subscribe_guest_wnf(uint32_t pid,uintptr_t out,uint64_t name,uint32_t stamp,
                                   uintptr_t callback,uintptr_t context,uintptr_t type,
                                   uint32_t group,uint32_t flags)
{
    enum {
        access_violation=0xc0000005, invalid_parameter=0xc000000d,
        no_memory=0xc0000017, not_supported=0xc00000bb
    };
    const struct guest_wnf_state *state=find_guest_wnf_state(name);
    uint32_t status=access_violation;
    begin_mapping();
    if (guest_can_access(out,sizeof(uint64_t),WRITE)) {
        uint64_t handle=0;
        if (!name || !callback) status=invalid_parameter;
        else if (!guest_can_access(callback,1,EXEC) || (type && !guest_can_access(type,16,READ)))
            status=access_violation;
        /* An older stamp can require asynchronous catch-up delivery.
         * Accept subscriptions that start at the current immutable value. */
        else if (!state || group || flags || stamp!=state->stamp) status=not_supported;
        else {
            struct guest_wnf_subscription *entry=guest_wnf_serial<UINT32_MAX ? vm_frames(PAGE) : NULL;
            status=no_memory;
            if (entry) {
                handle=UINT64_C(0x574e000000000000)|((uint64_t)pid<<32)|++guest_wnf_serial;
                *entry=(struct guest_wnf_subscription){guest_wnf_subscriptions,state,handle,callback,context};
                guest_wnf_subscriptions=entry;
                status=0;
            }
        }
        guest_write(out,&handle,sizeof(handle));
    }
    end_mapping();
    return status;
}

static uint32_t unsubscribe_guest_wnf(uint64_t handle)
{
    begin_mapping();
    struct guest_wnf_subscription **link=&guest_wnf_subscriptions;
    while (*link && (*link)->handle!=handle) link=&(*link)->next;
    struct guest_wnf_subscription *entry=*link;
    if (entry) {
        *link=entry->next;
        vm_release_frames(entry,PAGE);
    }
    end_mapping();
    return entry ? 0 : 0xc0000008; /* STATUS_INVALID_HANDLE */
}
