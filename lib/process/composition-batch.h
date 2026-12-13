/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The native channel reuses its command buffer. Keep the resource state in
 * private memory and publish a batch only after validating every command. */
enum { COMPOSITION_RESOURCE_LIMIT=4096 };
struct composition_resource {
    uint32_t type,handle;
    struct guest_section *section;
    uint64_t scalar[8];
    uint32_t reference[8],data[4];
};
struct composition_resources {
    struct composition_resource items[COMPOSITION_RESOURCE_LIMIT];
};

static void composition_drop_resources(struct composition_resources *old,
                                       struct composition_resources *next)
{
    if (!old) return;
    for (unsigned i=1;i<COMPOSITION_RESOURCE_LIMIT;i++) {
        struct guest_section *section=old->items[i].section;
        if (section && (!next || next->items[i].section!=section)) release_guest_section(section);
    }
    vm_release_frames(old,sizeof(*old));
}

static void composition_release_resources(struct composition_channel *channel)
{
    composition_drop_resources(channel->resources,NULL);
    channel->resources=NULL;
}

static uint32_t composition_apply(struct composition_resources *next,uintptr_t p,uint32_t bytes,uint32_t *commands)
{
    while (bytes) {
        uint32_t cmd[8]={0};
        if (bytes<8) return 0xc000000d;
        guest_read(cmd,p,bytes<sizeof(cmd) ? bytes : sizeof(cmd));
        if (!cmd[1] || cmd[1]>=COMPOSITION_RESOURCE_LIMIT) return 0xc000000d;
        struct composition_resource *r=&next->items[cmd[1]];
        if (cmd[0]!=2 && !r->type) return 0xc0000008;
        unsigned size;
        switch (cmd[0]) {
        case 2: /* CreateResource */
            if (r->type || !cmd[2] || cmd[3]) return 0xc000000d;
            r->type=cmd[2];
            size=16;
            break;
        case 4: /* ReleaseResource */
            *r=(struct composition_resource){0};
            size=8;
            break;
        case 0xa:
            r->handle=cmd[2];
            size=12;
            break;
        case 0xb:
            if (cmd[2]>=8 || cmd[3]) return 0xc00000bb;
            r->scalar[cmd[2]]=cmd[4]|((uint64_t)cmd[5]<<32);
            size=24;
            break;
        case 0xc:
            if (cmd[2]>=8) return 0xc00000bb;
            r->scalar[cmd[2]]=cmd[3];
            size=16;
            break;
        case 0xf:
            if (cmd[2] || cmd[3]!=sizeof(r->data)) return 0xc00000bb;
            __builtin_memcpy(r->data,cmd+4,sizeof(r->data));
            size=32;
            break;
        case 0x10:
            if (cmd[2]>=8 || cmd[3]>=COMPOSITION_RESOURCE_LIMIT) return 0xc00000bb;
            if (cmd[3] && !next->items[cmd[3]].type) return 0xc0000008;
            r->reference[cmd[2]]=cmd[3];
            size=16;
            break;
        default:
            return 0xc00000bb;
        }
        if (bytes<size) return 0xc000000d;
        bytes-=size;
        p+=size;
        ++*commands;
    }
    return 0;
}

static uint32_t composition_batch(struct composition_channel *channel,uint64_t used,
                                  uintptr_t count,uintptr_t retry)
{
    if (used>channel->size || used%4) return 0xc000000d;
    uint32_t status=0,commands=0;
    if (!guest_can_access(count,4,WRITE) || !guest_can_access(retry,1,WRITE) ||
        !guest_can_access(channel->address,used,READ)) status=0xc0000005;
    else if (used) {
        struct composition_resources *next=vm_frames(sizeof(*next));
        if (!next) status=0xc0000017;
        else {
            if (channel->resources) __builtin_memcpy(next,channel->resources,sizeof(*next));
            else __builtin_memset(next,0,sizeof(*next));
            status=composition_apply(next,channel->address,used,&commands);
            if (status) vm_release_frames(next,sizeof(*next));
            else {
                composition_drop_resources(channel->resources,next);
                channel->resources=next;
            }
        }
    }
    if (!status) {
        uint32_t zero=0;
        guest_write(count,&commands,4);
        guest_write(retry,&zero,1);
    }
    return status;
}
