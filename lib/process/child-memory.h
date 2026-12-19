/* Startup operations on an explicitly created, suspended guest process.
 * The recipient performs the operation with its own Wine view tree and
 * page table. Neither side can address the other's private Wasm memory. */
struct child_memory_packet {
    uint64_t address,size,zero_bits;
    uint32_t flags,protection,old,operation;
    unsigned char bytes[CHILD_MEMORY_CHUNK];
};
_Static_assert(offsetof(struct child_memory_packet,bytes)==CHILD_MEMORY_HEADER,"child memory wire header");

static uint32_t send_child_memory(unsigned handle,struct child_memory_packet *request,unsigned bytes)
{
    unsigned result[4]={0};
    return process_request(RPC_CHILD_MEMORY,handle,request->operation,request,
                           (const void *)(uintptr_t)(CHILD_MEMORY_HEADER+bytes),result);
}

uint32_t child_memory_call(unsigned op,uintptr_t process,uintptr_t *address,size_t *size,
                           uintptr_t zero_bits,unsigned flags,unsigned protection,unsigned *old)
{
    struct child_memory_packet request;
    request.operation=op==VM_FREE ? CHILD_FREE : op==VM_PROTECT ? CHILD_PROTECT : CHILD_ALLOCATE;
    request.address=*address;
    request.size=*size;
    request.zero_bits=request.operation==CHILD_ALLOCATE ? zero_bits : 0;
    request.flags=flags;
    request.protection=protection;
    request.old=~0u;
    unsigned status=send_child_memory(process,&request,0);
    if (!status) {
        *address=request.address;
        *size=request.size;
        if (old) *old=request.old;
    }
    return status;
}

uint32_t child_memory_transfer(uint64_t process,unsigned operation,uintptr_t args)
{
    struct { uint64_t address,buffer,size; } range;
    if (!process || process>UINT32_MAX) return 0xc0000008;
    if (operation!=CHILD_QUERY && operation!=CHILD_WRITE && operation!=CHILD_READ) return 0xc000000d;
    if (!guest_can_access(args,sizeof(range),READ)) return 0xc0000005;
    guest_read(&range,args,sizeof(range));
    if (operation==CHILD_QUERY) {
        if (range.size<48) return 0xc0000004;
        range.size=48;
    }
    if (range.size>UINTPTR_MAX-range.address) return 0xc000000d;
    if (range.size && !guest_can_access(range.buffer,range.size,operation==CHILD_WRITE ? READ : WRITE))
        return 0xc0000005;
    struct child_memory_packet request;
    for (size_t offset=0;offset<range.size;) {
        unsigned n=range.size-offset>CHILD_MEMORY_CHUNK ? CHILD_MEMORY_CHUNK : range.size-offset;
        request.address=range.address+offset;
        request.size=n;
        request.operation=operation;
        request.zero_bits=request.flags=request.protection=request.old=0;
        if (operation==CHILD_WRITE) {
            if (!guest_can_access(range.buffer+offset,n,READ)) return 0xc0000005;
            guest_read(request.bytes,range.buffer+offset,n);
        } else __builtin_memset(request.bytes,0,n);
        unsigned status=send_child_memory(process,&request,n);
        if (status) return status;
        if (operation!=CHILD_WRITE) {
            if (!guest_can_access(range.buffer+offset,n,WRITE)) return 0xc0000005;
            guest_write(range.buffer+offset,request.bytes,n);
        }
        offset+=n;
    }
    return 0;
}

/* Only the initial thread can be waiting in the startup rendezvous. */
static struct child_memory_packet initial_memory;
EXPORT("childMemoryBuffer") void *child_memory_buffer(void) { return &initial_memory; }
EXPORT("serviceChildMemory") unsigned service_child_memory(unsigned operation,unsigned length)
{
    struct child_memory_packet *m=&initial_memory;
    if (length<CHILD_MEMORY_HEADER || length>sizeof(*m) || m->operation!=operation) return 0xc000000d;
    if (operation==CHILD_ALLOCATE || operation==CHILD_FREE || operation==CHILD_PROTECT) {
        if (length!=CHILD_MEMORY_HEADER) return 0xc000000d;
        unsigned op=operation==CHILD_ALLOCATE ? VM_GUEST_ALLOC : operation==CHILD_FREE ? VM_FREE : VM_PROTECT;
        uintptr_t address=m->address;
        size_t size=m->size;
        unsigned status=wine_vm_call(op,UINTPTR_MAX,&address,&size,m->zero_bits,m->flags,m->protection,&m->old);
        m->address=address;
        m->size=size;
        return status;
    }
    if (m->size!=length-CHILD_MEMORY_HEADER) return 0xc000000d;
    if (operation==CHILD_QUERY && m->size==48) return child_virtual_memory_info(m->address,m->bytes);
    if (operation!=CHILD_READ && operation!=CHILD_WRITE) return 0xc000000d;
    if (!guest_can_access(m->address,m->size,operation==CHILD_WRITE ? WRITE : READ)) return 0x8000000d;
    if (operation==CHILD_WRITE) guest_write(m->address,m->bytes,m->size);
    else guest_read(m->bytes,m->address,m->size);
    return 0;
}
