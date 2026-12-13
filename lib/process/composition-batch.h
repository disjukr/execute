/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The native channel reuses its command buffer. Keep the resource state in
 * private memory and publish a batch only after validating every command. */
enum { COMPOSITION_RESOURCE_LIMIT=4096 };
struct composition_resource {
    uint32_t type,handle,share_key,hwnd,plane,shareable,binding,backing;
    struct guest_section *section;
    uint64_t input_sink,deleted_tag;
    uint32_t property_words,child_count;
    uint32_t children[128],properties[512];
};
enum { RESOURCE_PAGE_ITEMS=PAGE/sizeof(struct composition_resource),
       RESOURCE_PAGES=(COMPOSITION_RESOURCE_LIMIT+RESOURCE_PAGE_ITEMS-1)/RESOURCE_PAGE_ITEMS };
struct composition_resources {
    struct composition_resource *pages[RESOURCE_PAGES];
};
#define COMPOSITION_DIRECTORY_BYTES ((sizeof(struct composition_resources)+PAGE-1)&~(PAGE-1))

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
    vm_release_frames(old,COMPOSITION_DIRECTORY_BYTES);
}

static void composition_release_resources(struct composition_channel *channel)
{
    composition_drop_resources(channel->resources,NULL,1);
    channel->resources=NULL;
}

/* Store the original typed payload, including high-bit property keys used
 * by effect sources. Replacing a value must not grow the list each frame. */
static uint32_t composition_property(struct composition_resource *r,uintptr_t p,
                                     const uint32_t *cmd,unsigned size)
{
    unsigned words=size/4,used=r->property_words;
    uint32_t *props=r->properties;
    for (unsigned i=0;i<used;i+=props[i]) {
        if (props[i+1]!=cmd[0] || props[i+2]!=cmd[2]) continue;
        unsigned length=props[i];
        for (unsigned j=i;j+length<used;j++) props[j]=props[j+length];
        used-=length;
        break;
    }
    if (words>sizeof(r->properties)/4-used) return 0xc00000bb;
    props[used]=words;
    props[used+1]=cmd[0];
    guest_read(props+used+2,p+8,size-8);
    r->property_words=used+words;
    return 0;
}

static uint32_t composition_child(struct composition_resources *state,struct composition_resource *r,
                                  const uint32_t *cmd)
{
    unsigned child=cmd[2],count=r->child_count,i=0;
    while (i<count && r->children[i]!=child) i++;
    if (cmd[0]==0x17) {
        if (!child) {
            r->child_count=0;
            return 0;
        }
        if (i==count) return 0xc0000008;
        for (;i+1<count;i++) r->children[i]=r->children[i+1];
        --r->child_count;
        return 0;
    }
    struct composition_resource *target=composition_find(state,child);
    if (!target || !target->type || target==r || i!=count) return 0xc000000d;
    if (count>=sizeof(r->children)/4) return 0xc00000bb;
    if (cmd[4]) {
        for (i=0;i<count && r->children[i]!=cmd[4];i++);
        if (i==count) return 0xc0000008;
        if (cmd[3]) ++i;
    } else {
        /* AddVisual(child, TRUE, NULL) is above the bottom boundary.
         * FALSE with no sibling is below the top boundary. */
        i=cmd[3] ? 0 : count;
    }
    for (unsigned j=count;j>i;j--) r->children[j]=r->children[j-1];
    r->children[i]=child;
    ++r->child_count;
    return 0;
}

static uint32_t composition_apply(const struct composition_resources *old,struct composition_resources *next,
                                  uintptr_t p,uint32_t bytes,uint32_t *commands)
{
    while (bytes) {
        uint32_t cmd[8]={0};
        if (bytes<8) return 0xc000000d;
        guest_read(cmd,p,bytes<sizeof(cmd) ? bytes : sizeof(cmd));
        /* CommitToKernel can end its stream with a channel-wide marker. */
        if (cmd[0]==5 && bytes==16 && !cmd[1] && !cmd[2] && !cmd[3]) {
            ++*commands;
            return 0;
        }
        if (!cmd[1] || cmd[1]>=COMPOSITION_RESOURCE_LIMIT) return 0xc000000d;
        unsigned index=cmd[1]/RESOURCE_PAGE_ITEMS;
        if (!next->pages[index] || (old && next->pages[index]==old->pages[index])) {
            struct composition_resource *page=vm_frames(PAGE);
            if (!page) return 0xc0000017;
            if (next->pages[index]) __builtin_memcpy(page,next->pages[index],PAGE);
            next->pages[index]=page;
        }
        struct composition_resource *r=composition_find(next,cmd[1]);
        if (cmd[0]!=2 && cmd[0]!=3 && !r->type) return 0xc0000008;
        unsigned size;
        switch (cmd[0]) {
        case 2: /* CreateResource */
            if (r->type || !cmd[2] || cmd[3]>1) return 0xc000000d;
            r->type=cmd[2];
            r->shareable=cmd[3];
            size=16;
            break;
        case 3: { /* OpenSharedResource. The caller can close the handle after this batch. */
            if (bytes<24 || r->type || !cmd[4] || cmd[5]>1) return 0xc000000d;
            if (cmd[3]) return 0xc0000008;
            unsigned values[4]={0};
            uint32_t status=process_request(RPC_COMPOSITION_OPEN_RESOURCE,cmd[2],0,NULL,NULL,values);
            if (status) return status;
            if (values[3] && values[3]!=cmd[4]) return 0xc0000024;
            r->type=cmd[4];
            r->shareable=cmd[5];
            r->share_key=values[0];
            r->hwnd=values[1];
            r->plane=values[2];
            size=24;
            break;
        }
        case 4: /* ReleaseResource */
            *r=(struct composition_resource){0};
            size=8;
            break;
        case 9: { /* OpenSharedResourceHandle ends the batch with an in-place reply. */
            if (bytes!=16 || !r->shareable) return 0xc000000d;
            if (!guest_can_access(p+8,8,WRITE)) return 0xc0000005;
            unsigned values[4]={0};
            uint32_t status=process_request(RPC_COMPOSITION_EXPORT_RESOURCE,r->share_key,r->type,NULL,NULL,values);
            if (status) return status;
            uint64_t handle=values[0];
            r->share_key=values[1];
            guest_write(p+8,&handle,8);
            size=16;
            break;
        }
        case 0xa:
            r->handle=cmd[2];
            size=12;
            break;
        case 0xd: /* Handle */
            if (r->type==0x29 && !cmd[2]) {
                if (bytes<24 || cmd[5]) return 0xc000000d;
                unsigned values[4]={0};
                if (cmd[4]) {
                    uint32_t status=process_request(RPC_COMPOSITION_LOOKUP_SURFACE,cmd[4],0,NULL,NULL,values);
                    if (status) return status;
                }
                r->binding=values[0];
                r->backing=values[1];
            }
            /* fall through */
        case 0xb: /* Integer */
            size=24;
            break;
        case 0xc: size=16; break;
        case 0xf:
            if (bytes<16 || cmd[3]>bytes-16) return 0xc000000d;
            size=16+((cmd[3]+3)&~3u);
            break;
        case 0x10: /* Reference */
        case 0x12: /* Animation */
            if (cmd[3]) {
                struct composition_resource *target=composition_find(next,cmd[3]);
                if (!target || !target->type) return 0xc0000008;
            }
            size=16;
            break;
        case 0x11:
            if (bytes<16 || cmd[3]>(bytes-16)/4) return 0xc000000d;
            size=16+4*cmd[3];
            break;
        case 0x13:
            r->deleted_tag=cmd[2]|((uint64_t)cmd[3]<<32);
            size=16;
            break;
        case 0x14: size=20; break;
        case 0x16:
            r->input_sink=cmd[2]|((uint64_t)cmd[3]<<32);
            size=16;
            break;
        case 0x17: size=12; break;
        default:
            return 0xc00000bb;
        }
        if (bytes<size) return 0xc000000d;
        uint32_t status=0;
        if (cmd[0]>=0xb && cmd[0]<=0x12) status=composition_property(r,p,cmd,size);
        if (cmd[0]==0x14 || cmd[0]==0x17) status=composition_child(next,r,cmd);
        if (status) return status;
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
        (used && !guest_can_access(channel->address,used,READ))) status=0xc0000005;
    else if (used) {
        struct composition_resources *next=vm_frames(COMPOSITION_DIRECTORY_BYTES);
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
