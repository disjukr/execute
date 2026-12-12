/* SPDX-License-Identifier: GPL-2.0-or-later */
enum composition_operation { COMPOSITION_FRAME_STATISTICS, COMPOSITION_CREATE_CHANNEL, COMPOSITION_DESTROY_CHANNEL, COMPOSITION_OPERATION_COUNT };
static uint64_t composition_pc[COMPOSITION_OPERATION_COUNT];
EXPORT("bindCompositionPC") void bind_composition_pc(unsigned op,uint64_t pc)
{
    uint64_t unset=0;
    if (pc && op<COMPOSITION_OPERATION_COUNT)
        __atomic_compare_exchange_n(&composition_pc[op],&unset,pc,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}

/* DCOMPOSITION_FRAME_STATISTICS for the virtual 60 Hz desktop. */
static uint32_t composition_statistics(uint64_t out)
{
    struct { uint64_t last; uint32_t numerator,denominator; uint64_t now,frequency,next; } stats;
    if (!guest_can_access(out,sizeof(stats),WRITE)) return 0xc0000005;
    const uint64_t hz=EXECUTE_QPC_FREQUENCY,now=performance_counter();
    uint64_t second=now-now%hz,frame=(now%hz)*60/hz;
    stats.last=second+(frame*hz+59)/60;
    stats.numerator=60;
    stats.denominator=1;
    stats.now=now;
    stats.frequency=hz;
    stats.next=second+((frame+1)*hz+59)/60;
    guest_write(out,&stats,sizeof(stats));
    return 0;
}

/* Each channel owns one page-aligned guest command buffer. */
static struct composition_channel {
    uint32_t id,size;
    uint64_t address;
} composition_channels[64];
static uint32_t composition_serial=0x5c000000;

static uint32_t composition_create_channel(uint64_t handle,uint64_t size,uint64_t address)
{
    uint32_t bytes;
    if (!guest_can_access(handle,4,WRITE) || !guest_can_access(size,4,READ|WRITE) ||
        !guest_can_access(address,8,WRITE)) return 0xc0000005;
    guest_read(&bytes,size,4);
    if (!bytes || bytes>0x1000000) return 0xc000000d;
    bytes=(bytes+PAGE-1)&~(PAGE-1);
    for (unsigned i=0;i<sizeof(composition_channels)/sizeof(*composition_channels);i++) {
        struct composition_channel *channel=&composition_channels[i];
        if (channel->id) continue;
        uint64_t view=map_guest_data_view(bytes,1);
        if (!view) break;
        *channel=(struct composition_channel){++composition_serial,bytes,view};
        guest_write(handle,&channel->id,4);
        guest_write(size,&bytes,4);
        guest_write(address,&view,8);
        return 0;
    }
    return 0xc0000017;
}

static uint32_t composition_destroy_channel(uint32_t id)
{
    if (id) for (unsigned i=0;i<sizeof(composition_channels)/sizeof(*composition_channels);i++) {
        struct composition_channel *channel=&composition_channels[i];
        if (channel->id!=id) continue;
        discard_guest_data_view(channel->address);
        *channel=(struct composition_channel){0};
        return 0;
    }
    return 0xc0000008;
}
