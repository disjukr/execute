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
enum { RESOURCE_PAGE_ITEMS=PAGE/sizeof(struct composition_resource),
       RESOURCE_PAGES=(COMPOSITION_RESOURCE_LIMIT+RESOURCE_PAGE_ITEMS-1)/RESOURCE_PAGE_ITEMS };
struct composition_resources {
    struct composition_resource *pages[RESOURCE_PAGES];
};
_Static_assert(sizeof(struct composition_resources)<=PAGE,"resource directory");

static struct composition_resource *composition_find(struct composition_resources *state,unsigned id)
{
    if (!state || !id || id>=COMPOSITION_RESOURCE_LIMIT) return NULL;
    struct composition_resource *page=state->pages[id/RESOURCE_PAGE_ITEMS];
    return page ? &page[id%RESOURCE_PAGE_ITEMS] : NULL;
}

static void composition_drop_resources(struct composition_resources *old,
                                       struct composition_resources *next,int committed)
{
    if (!old) return;
    for (unsigned i=0;i<RESOURCE_PAGES;i++) {
        struct composition_resource *page=old->pages[i],*keep=next ? next->pages[i] : NULL;
        if (!page || page==keep) continue;
        /* Pending pages borrow the original section references until publication. */
        if (committed) for (unsigned j=0;j<RESOURCE_PAGE_ITEMS;j++) {
            struct guest_section *section=page[j].section;
            if (section && (!keep || keep[j].section!=section)) release_guest_section(section);
        }
        vm_release_frames(page,PAGE);
    }
    vm_release_frames(old,PAGE);
}

static void composition_release_resources(struct composition_channel *channel)
{
    composition_drop_resources(channel->resources,NULL,1);
    channel->resources=NULL;
}

static uint32_t composition_apply(const struct composition_resources *old,struct composition_resources *next,
                                  uintptr_t p,uint32_t bytes,uint32_t *commands)
{
    while (bytes) {
        uint32_t cmd[8]={0};
        if (bytes<8) return 0xc000000d;
        guest_read(cmd,p,bytes<sizeof(cmd) ? bytes : sizeof(cmd));
        if (!cmd[1] || cmd[1]>=COMPOSITION_RESOURCE_LIMIT) return 0xc000000d;
        unsigned index=cmd[1]/RESOURCE_PAGE_ITEMS;
        if (!next->pages[index] || (old && next->pages[index]==old->pages[index])) {
            struct composition_resource *page=vm_frames(PAGE);
            if (!page) return 0xc0000017;
            if (next->pages[index]) __builtin_memcpy(page,next->pages[index],PAGE);
            next->pages[index]=page;
        }
        struct composition_resource *r=composition_find(next,cmd[1]);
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
            if (cmd[3]) {
                struct composition_resource *target=composition_find(next,cmd[3]);
                if (!target || !target->type) return 0xc0000008;
            }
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
        struct composition_resources *next=vm_frames(PAGE);
        if (!next) status=0xc0000017;
        else {
            if (channel->resources) __builtin_memcpy(next,channel->resources,sizeof(*next));
            status=composition_apply(channel->resources,next,channel->address,used,&commands);
            if (status) composition_drop_resources(next,channel->resources,0);
            else {
                composition_drop_resources(channel->resources,next,1);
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
