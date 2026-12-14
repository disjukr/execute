/* SPDX-License-Identifier: GPL-2.0-or-later */
enum composition_operation { COMPOSITION_FRAME_STATISTICS, COMPOSITION_CREATE_CHANNEL, COMPOSITION_DESTROY_CHANNEL,
    COMPOSITION_CONNECT, COMPOSITION_SUBMIT, COMPOSITION_BATCH,
    COMPOSITION_BATCH_ID, COMPOSITION_RELEASE_ALL, COMPOSITION_WAIT,
    COMPOSITION_CREATE_SURFACE, COMPOSITION_BIND_SURFACE, COMPOSITION_BIND_SECTION,
    COMPOSITION_SET_EVENT, COMPOSITION_SYNCHRONIZE, COMPOSITION_CREATE_TOKEN,
    COMPOSITION_UNBIND_SURFACE, COMPOSITION_TELEMETRY_APP_ID,
    COMPOSITION_BATCH_FRAME, COMPOSITION_FRAME_ID, COMPOSITION_CREATE_SHARED, COMPOSITION_WAIT_CLOCK,
    COMPOSITION_OPERATION_COUNT };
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
enum { COMPOSITION_FRAME_HISTORY=64 };
static uint64_t composition_frame;
static struct composition_channel {
    uint32_t id,size;
    uint64_t address,connection;
    uint32_t endpoint,commits,has_event;
    struct composition_resources *resources;
    uint64_t frames[COMPOSITION_FRAME_HISTORY];
} composition_channels[COMPOSITION_CHANNEL_LIMIT];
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

static struct composition_channel *composition_channel_for(uint32_t id)
{
    if (id) for (unsigned i=0;i<sizeof(composition_channels)/sizeof(*composition_channels);i++) {
        struct composition_channel *channel=&composition_channels[i];
        if (channel->id!=id) continue;
        return channel;
    }
    return NULL;
}

#include "composition-atlas.h"
#include "composition-batch.h"
#include "composition-scene.h"
__attribute__((import_module("browser"), import_name("compositionCommit")))
unsigned composition_commit(uint64_t records,unsigned count,const struct scene_record *snapshot);

static uint32_t composition_dispatch(unsigned op,uint64_t first,uint64_t second,uint64_t third)
{
    if (op==COMPOSITION_FRAME_STATISTICS) return composition_statistics(first);
    if (op==COMPOSITION_FRAME_ID) {
        /* The virtual desktop confirms and completes each submission synchronously. */
        if ((uint32_t)first>2) return 0xc000000d;
        if (!guest_can_access(second,8,WRITE)) return 0xc0000005;
        guest_write(second,&composition_frame,8);
        return 0;
    }
    if (op==COMPOSITION_CREATE_SHARED) {
        if (!(uint32_t)first) return 0xc000000d;
        if (!guest_can_access(second,8,WRITE)) return 0xc0000005;
        unsigned values[4]={0};
        uint32_t status=process_request(RPC_COMPOSITION_EXPORT_RESOURCE,0,(uint32_t)first,NULL,NULL,values);
        if (!status) {
            uint64_t handle=values[0];
            guest_write(second,&handle,sizeof(handle));
        }
        return status;
    }
    if (op==COMPOSITION_CREATE_SURFACE) {
        /* Unnamed surface with default security, as used by DCompositionCreateSurfaceHandle. */
        if (first) return 0xc00000bb;
        if (!guest_can_access(third,8,WRITE)) return 0xc0000005;
        unsigned values[4]={0};
        uint32_t status=process_request(RPC_COMPOSITION_SURFACE_CREATE,second,0,NULL,NULL,values);
        if (!status) {
            uint64_t handle=values[0];
            guest_write(third,&handle,sizeof(handle));
        }
        return status;
    }
    if (op==COMPOSITION_CREATE_TOKEN) {
        /* Each dirty rectangle names its surface. Pin each distinct atlas
         * once, in update order, before making the token visible. */
        uint32_t surfaces[WARP_KMT_HANDLE_LIMIT],origins[WARP_KMT_HANDLE_LIMIT];
        uint32_t count=(uint32_t)second,expected=(uint32_t)third,unique=0;
        if (!count || !expected || expected>count || expected>WARP_KMT_HANDLE_LIMIT)
            return 0xc000000d;
        if (!guest_can_access(first,(uint64_t)count*24,READ) || !guest_can_access(regs.gpr[9],8,READ) ||
            !guest_can_access(regs.gpr[4]+40,16,READ)) return 0xc0000005;
        uint64_t id=stack_argument(40),out=stack_argument(48),luid;
        if (!guest_can_access(id,8,WRITE) || !guest_can_access(out,8,WRITE)) return 0xc0000005;
        guest_read(&luid,regs.gpr[9],8);
        if (luid!=EXECUTE_WARP_LUID && !(luid==1 && next_browser_atlas)) return 0xc00000bb;
        for (uint32_t i=0;i<count;i++) {
            uint64_t surface;
            guest_read(&surface,first+(uint64_t)i*24,8);
            if (surface>UINT32_MAX) return 0xc0000008;
            unsigned j=0;
            while (j<unique && surfaces[j]!=surface) j++;
            if (j<unique) continue;
            if (unique==expected) return 0xc000000d;
            int32_t rect[4];
            guest_read(rect,first+(uint64_t)i*24+8,16);
            origins[unique]=luid==1 && rect[0]>=0 && rect[1]>=0 &&
                rect[0]<rect[2] && rect[1]<rect[3] && rect[2]<=2048 && rect[3]<=2048
                ? (unsigned)rect[0]|((unsigned)rect[1]<<16) : 0;
            surfaces[unique++]=surface;
        }
        if (unique!=expected) return 0xc000000d;
        unsigned values[4]={0};
        uint64_t token=0,binding=0;
        for (unsigned i=0;i<unique;i++) {
            uint32_t status=process_request(RPC_COMPOSITION_CREATE_TOKEN,surfaces[i],token,NULL,NULL,values);
            if (status) {
                if (token) process_request(RPC_NATIVE_OBJECT_CLOSE,token,0,NULL,NULL,values);
                return status;
            }
            if (!i) {
                token=values[0];
                binding=values[1];
            }
            if (origins[i]) {
                status=process_request(RPC_COMPOSITION_TOKEN_ORIGIN,token,origins[i],NULL,NULL,values);
                if (status) {
                    process_request(RPC_NATIVE_OBJECT_CLOSE,token,0,NULL,NULL,values);
                    return status;
                }
            }
        }
        guest_write(id,&binding,8);
        guest_write(out,&token,8);
        return 0;
    }
    if (op==COMPOSITION_CREATE_CHANNEL) return composition_create_channel(first,second,third);
    if (op==COMPOSITION_UNBIND_SURFACE) {
        if (first>UINT32_MAX) return 0xc0000008;
        if ((uint32_t)second!=1) return 0xc00000bb;
        unsigned values[4]={0};
        uint32_t status=process_request(RPC_COMPOSITION_SURFACE_BIND,first,0,NULL,NULL,values);
        if (!status && __atomic_load_n(&warp_waiting_for_close,__ATOMIC_ACQUIRE)) {
            begin_mapping();
            collect_warp_backings();
            end_mapping();
        }
        return status;
    }
    if (op==COMPOSITION_BIND_SURFACE) {
        /* The WARP D3D11 path binds an unnamed, single-producer surface. */
        if (first>UINT32_MAX) return 0xc0000008;
        if ((uint32_t)second!=1 || third || regs.gpr[9]) return 0xc00000bb;
        if (!guest_can_access(regs.gpr[4]+40,16,READ)) return 0xc0000005;
        uint64_t tag=stack_argument(40),data=stack_argument(48);
        if (!guest_can_access(tag,8,READ) || !guest_can_access(data,0xb0,READ) || !guest_can_access(data,8,WRITE))
            return 0xc0000005;
        uint64_t kind,resource,luid;
        guest_read(&kind,tag,8);
        if (kind!=2) return 0xc00000bb;
        guest_read(&resource,data+0xa0,8);
        guest_read(&luid,data+0xa8,8);
        if (luid!=EXECUTE_WARP_LUID) return 0xc00000bb;
        if (!resource || resource>UINT32_MAX) return 0xc0000008;
        unsigned values[4]={0};
        uint32_t status=process_request(RPC_COMPOSITION_SURFACE_BIND,first,resource,NULL,NULL,values);
        if (!status) {
            uint64_t binding=values[0];
            guest_write(data,&binding,8);
        }
        return status;
    }
    if (first>UINT32_MAX) return 0xc0000008;
    struct composition_channel *channel=composition_channel_for(first);
    if (!channel) return 0xc0000008;
    unsigned slot=channel-composition_channels,values[4]={0};
    switch (op) {
    case COMPOSITION_TELEMETRY_APP_ID:
        /* DComp passes at most 150 UTF-16 units. The browser has no
         * telemetry sink, so validate the channel and range without retaining the ID. */
        if (second>150) return 0xc000000d;
        return !second || guest_can_access(third,second*2,READ) ? 0 : 0xc0000005;
    case COMPOSITION_SET_EVENT: {
        if (second>UINT32_MAX) return 0xc0000008;
        uint32_t status=process_request(RPC_COMPOSITION_SET_EVENT,second,slot,NULL,NULL,values);
        if (!status) channel->has_event=!!second;
        return status;
    }
    case COMPOSITION_BIND_SECTION: {
        if (second>=COMPOSITION_RESOURCE_LIMIT) return 0xc0000008;
        struct composition_resource *r=composition_find(channel->resources,second);
        if (!r) return 0xc0000008;
        if (r->type!=0x9b || r->section || !third || third>0x1000000) return 0xc000000d;
        return create_composition_section(regs.gpr[9],third,&r->section);
    }
    case COMPOSITION_DESTROY_CHANNEL:
        if (channel->has_event) process_request(RPC_COMPOSITION_SET_EVENT,0,slot,NULL,NULL,values);
        composition_release_resources(channel);
        discard_guest_data_view(channel->address);
        *channel=(struct composition_channel){0};
        return 0;
    case COMPOSITION_CONNECT:
        channel->endpoint=second;
        channel->connection=third;
        return 0;
    case COMPOSITION_SUBMIT: {
        uint32_t sequence=channel->commits+1;
        uint8_t rejected=0;
        if (!guest_can_access(second,4,WRITE) || !guest_can_access(third,1,WRITE)) return 0xc0000005;
        channel->commits=sequence;
        channel->frames[sequence%COMPOSITION_FRAME_HISTORY]=++composition_frame;
        guest_write(second,&sequence,4);
        guest_write(third,&rejected,1);
        if (channel->has_event) return process_request(RPC_COMPOSITION_SIGNAL_EVENT,0,slot,NULL,NULL,values);
        return 0;
    }
    case COMPOSITION_BATCH_FRAME: {
        uint32_t batch=second;
        if (channel->commits-batch>=COMPOSITION_FRAME_HISTORY) return 0xc000000d;
        if (!guest_can_access(third,8,WRITE)) return 0xc0000005;
        guest_write(third,&channel->frames[batch%COMPOSITION_FRAME_HISTORY],8);
        return 0;
    }
    case COMPOSITION_BATCH_ID:
        if (second>2) return 0xc000000d;
        if (!guest_can_access(third,4,WRITE)) return 0xc0000005;
        guest_write(third,&channel->commits,4);
        return 0;
    case COMPOSITION_RELEASE_ALL:
        composition_release_resources(channel);
        return 0;
    case COMPOSITION_SYNCHRONIZE:
        /* Channel batches publish synchronously under this same mapping lease. */
    case COMPOSITION_WAIT:
        return 0;
    case COMPOSITION_BATCH:
        return composition_batch(channel,second,third,regs.gpr[9]);
    default:
        return 0xc00000bb;
    }
}

/* WARP presents a token before its rendering threads have necessarily
 * populated the atlas. Never hold the mapping writer lease while waiting
 * for them. A separate notification preserves the driver's own event. */
static uint32_t composition_wait_pixels(unsigned id)
{
    for (;;) {
        struct composition_channel *channel=composition_channel_for(id);
        if (!channel || !channel->resources) return 0;
        unsigned serial=0;
        for (unsigned i=1;i<COMPOSITION_RESOURCE_LIMIT;i++) {
            struct composition_resource *r=composition_find(channel->resources,i);
            if (!r || !r->backing) continue;
            struct warp_kmt_handle *b=find_warp_kmt_handle(r->backing,WARP_BACKING);
            if (b && b->submission && b->presented_binding==r->binding) {
                serial=b->submission;
                break;
            }
        }
        if (!serial) return 0;
        end_mapping();
        unsigned values[4]={0};
        /* SYNCHRONIZE | EVENT_MODIFY_STATE, initially unsignalled, auto-reset. */
        uint32_t status=process_request(RPC_EVENT_CREATE,0x100002,0,NULL,NULL,values);
        if (!status) {
            unsigned event=values[0];
            status=process_request(RPC_WARP_ENQUEUE_CPU_EVENT,event,serial,NULL,NULL,values);
            if (!status) status=process_request(RPC_OBJECT_WAIT,event,2000,NULL,NULL,values);
            process_request(RPC_NATIVE_OBJECT_CLOSE,event,0,NULL,NULL,values);
        }
        begin_mapping();
        if (status) return status;
        /* Serials are process-wide. A newer present, channel destruction or
         * handle reuse during the wait must be observed before snapshotting. */
        for (unsigned i=0;i<WARP_KMT_HANDLE_LIMIT;i++) {
            struct warp_kmt_handle *b=&warp_kmt_handles[i];
            if (b->kind==WARP_BACKING && b->submission==serial) b->submission=0;
        }
    }
}

__attribute__((import_module("browser"),import_name("nativeWaitMultiple")))
unsigned native_wait_multiple(unsigned count,const uint32_t *handles,unsigned mode,unsigned alertable,int64_t timeout);
__attribute__((import_module("browser"),import_name("futexWait")))
extern int host_wait(int32_t *,double);

/* A frame boundary is an additional wait source, after the supplied handles.
 * Never hold the mapping lease while waiting for another thread to signal. */
static uint32_t composition_wait_clock(uint32_t count,uint64_t handles,uint32_t timeout)
{
    uint32_t objects[63];
    if (count>63) return 0xc000000d;
    if (count && !guest_can_access(handles,count*8,READ)) return 0xc0000005;
    for (unsigned i=0;i<count;i++) {
        uint64_t h;
        guest_read(&h,handles+8*i,8);
        if (h>=0xfffffffau) return 0xc0000008;
        objects[i]=h;
    }
    const uint64_t hz=EXECUTE_QPC_FREQUENCY,now=performance_counter()%hz;
    const uint64_t next=((now*60/hz+1)*hz+59)/60;
    uint64_t ticks=((next-now)*10000000+hz-1)/hz;
    int expired=ticks>(uint64_t)timeout*10000;
    if (expired) ticks=(uint64_t)timeout*10000;
    if (count) {
        uint32_t status=native_wait_multiple(count,objects,NATIVE_WAIT_ANY,0,-(int64_t)ticks);
        if (status!=0x102) return status;
    } else if (ticks) {
        int32_t word=0;
        host_wait(&word,ticks/10000.0);
    }
    return expired?0x102:count;
}

static uint32_t composition_request(unsigned op,uint64_t first,uint64_t second,uint64_t third)
{
    if (op==COMPOSITION_WAIT_CLOCK) return composition_wait_clock(first,second,third);
    /* Serialize channel lookup through publication, including section binding.
     * Surface RPCs run without the mapping writer lease. */
    if (op==COMPOSITION_CREATE_SURFACE || op==COMPOSITION_BIND_SURFACE ||
        op==COMPOSITION_UNBIND_SURFACE ||
        op==COMPOSITION_CREATE_TOKEN || op==COMPOSITION_FRAME_STATISTICS)
        return composition_dispatch(op,first,second,third);
    begin_mapping();
    uint32_t status=op==COMPOSITION_SUBMIT ? composition_wait_pixels(first) : 0;
    if (!status) status=composition_dispatch(op,first,second,third);
    struct composition_scene scene={0};
    int ready=!status && op==COMPOSITION_SUBMIT &&
        composition_snapshot(&scene,composition_channel_for(first)->resources);
    end_mapping();
    if (scene.records) {
        if (ready) composition_commit(0,scene.used,scene.records);
        begin_mapping();
        vm_release_frames(scene.records,scene.capacity*16);
        end_mapping();
    }
    return status;
}
