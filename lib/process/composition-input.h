/* SPDX-License-Identifier: GPL-2.0-or-later */
static uint64_t composition_input_pc[2];
EXPORT("bindCompositionInputPC") void bind_composition_input_pc(unsigned op,uint64_t pc)
{
    if (op<2 && !composition_input_pc[op]) composition_input_pc[op]=pc;
}

static uint32_t composition_input_request(int close,uint64_t arg,uint64_t out)
{
    unsigned values[4]={0};
    if (close) {
        if (!arg || arg>UINT32_MAX) return 0xc0000008;
        return process_request(RPC_COMPOSITION_INPUT_CLOSE,arg,0,NULL,NULL,values);
    }
    /* AMD64 InputStateManager supplies four identical HWND destinations.
     * Distinct queues and transformed routes need separate routing support. */
    struct {
        uint64_t size;
        struct { uint64_t kind,hwnd,reserved[5]; } route[4];
    } desc;
    _Static_assert(sizeof(desc)==0xe8,"composition input sink description");
    if (!guest_can_access(arg,8,READ)) return 0xc0000005;
    guest_read(&desc.size,arg,8);
    if (desc.size!=sizeof(desc)) return 0xc000000d;
    if (!guest_can_access(arg,sizeof(desc),READ) || !guest_can_access(out,8,WRITE)) return 0xc0000005;
    guest_read(&desc,arg,sizeof(desc));
    if (!desc.route[0].hwnd || desc.route[0].hwnd>UINT32_MAX) return 0xc0000008;
    for (unsigned i=0;i<4;++i) {
        if (desc.route[i].kind!=2 || desc.route[i].hwnd!=desc.route[0].hwnd) return 0xc00000bb;
        for (unsigned j=0;j<5;++j) if (desc.route[i].reserved[j]) return 0xc00000bb;
    }
    uint32_t status=process_request(RPC_COMPOSITION_INPUT_CREATE,desc.route[0].hwnd,0,NULL,NULL,values);
    if (!status) {
        uint64_t handle=values[0];
        guest_write(out,&handle,sizeof(handle));
    }
    return status;
}
