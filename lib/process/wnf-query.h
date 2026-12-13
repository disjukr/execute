/* Query guest graphics and energy states without opening the host WNF namespace. */
struct guest_wnf_state {
    uint64_t name;
    uint32_t stamp,size,data[2];
};

static const struct guest_wnf_state *find_guest_wnf_state(uint64_t name)
{
    static const struct guest_wnf_state states[]={
        /* WNF_DWM_COMPOSITIONCAPABILITIES. No hardware capability updates
         * are published for the guest software compositor. */
        {UINT64_C(0x418b1929a3bc2835),0,0,{0}},
        /* WNF_IMSN_TRANSPARENCYPOLICY. The guest shell has no published
         * transparency override. Let XAML use its default policy. */
        {UINT64_C(0x0f950324a3bc4035),0,0,{0}},
        /* Saver mode bit 1 is clear on the guest desktop. */
        {UINT64_C(0x41c6013da3bc2075),1,8,{1,UINT32_MAX}},
        {UINT64_C(0x41c61629a3bd0075),0,0,{0}},
        /* Windows.Graphics.Display subscribes to display configuration
         * notifications. The virtual monitor has no pending changes. */
        {UINT64_C(0x41c61629a3bc1035),0,0,{0}},
        {UINT64_C(0x41c61629a3bc9035),0,0,{0}},
        {UINT64_C(0x41c61629a3bc7075),0,0,{0}},
        {UINT64_C(0x41c61629a3bca075),0,0,{0}},
        {UINT64_C(0x41c61629a3bcd075),0,0,{0}},
        /* Native DXCore subscribes to trim requests through this state.
         * The guest software adapter has no VidMm residency pressure events. */
        {UINT64_C(0x41c61629a3bc30b5),0,0,{0}},
        /* D3D11 watches for device removal. The guest software adapter has
         * no published removal event. */
        {UINT64_C(0x41c61629a3bc60b5),0,0,{0}},
        /* IDXGIFactory7::RegisterAdaptersChangedEvent queries and then
         * subscribes to these five states. The guest adapter set is fixed. */
        {UINT64_C(0x41c61629a3bc8075),0,0,{0}},
        {UINT64_C(0x41c61629a3bc8875),0,0,{0}},
        {UINT64_C(0x41c61629a3bcb835),0,0,{0}},
        {UINT64_C(0x41c61629a3bcc035),0,0,{0}},
        {UINT64_C(0x41c61629a3bc5835),0,0,{0}},
    };
    for (unsigned i=0;i<sizeof(states)/sizeof(*states);++i)
        if (states[i].name==name) return &states[i];
    return NULL;
}

/* These built-in states are read-only views of guest policy. Publishing
 * must neither overwrite those views nor escape into the host namespace. */
static uint32_t publish_guest_wnf_state(uint64_t name,uintptr_t type,uintptr_t buffer,
                                       uint32_t size,uintptr_t scope)
{
    if (!name) return 0xc000000d; /* STATUS_INVALID_PARAMETER */
    if (scope || !find_guest_wnf_state(name)) return 0xc00000bb; /* STATUS_NOT_SUPPORTED */
    if ((type && !guest_can_access(type,16,READ)) ||
        (size && !guest_can_access(buffer,size,READ))) return 0xc0000005;
    return 0xc0000022; /* STATUS_ACCESS_DENIED */
}

static uint32_t query_guest_wnf_state(uintptr_t name,uintptr_t type,uintptr_t scope,
                                      uintptr_t stamp_out,uintptr_t buffer,uintptr_t size_out)
{
    enum {
        access_violation=0xc0000005, invalid_parameter=0xc000000d,
        buffer_too_small=0xc0000023, not_supported=0xc00000bb
    };
    uint64_t state_name;
    uint32_t capacity;
    if (!guest_can_access(name,sizeof(state_name),READ) ||
        (type && !guest_can_access(type,16,READ)) ||
        !guest_can_access(stamp_out,sizeof(uint32_t),WRITE) ||
        !guest_can_access(size_out,sizeof(capacity),READ|WRITE)) return access_violation;
    guest_read(&state_name,name,sizeof(state_name));
    guest_read(&capacity,size_out,sizeof(capacity));
    if (!state_name) return invalid_parameter;
    const struct guest_wnf_state *state=find_guest_wnf_state(state_name);
    if (scope || !state) return not_supported;

    const uint32_t size=state->size;
    /* Probe only the portion the guest provider can address, including a
     * nonempty buffer supplied for a state that has no data. */
    const uint32_t span=size && size<capacity ? size : capacity;
    if (capacity && !guest_can_access(buffer,size ? span : 1,WRITE)) return access_violation;
    guest_write(stamp_out,&state->stamp,sizeof(state->stamp));
    guest_write(size_out,&size,sizeof(size));
    if (capacity<size) return buffer_too_small;
    if (size) guest_write(buffer,state->data,size);
    return 0;
}
