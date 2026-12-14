/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Combine Wine server/process.c list_processes and ntdll/unix/system.c
 * get_system_process_info without an intermediate Unix server reply.
 * The server is wasm32. Pointer-sized fields in the guest are AMD64. */
struct guest_thread_info {
    uint64_t kernel_time, user_time, created;
    uint32_t ticks, pad;
    uint64_t start, pid, tid;
    uint32_t priority, base_priority, switches, state, wait_reason, reserved;
};

struct guest_process_info {
    uint32_t next, threads;
    uint64_t reserved[3], created, user_time, kernel_time;
    uint16_t length, maximum;
    uint32_t pad;
    uint64_t name;
    uint32_t priority, pad2;
    uint64_t pid, parent;
    uint32_t handles, session;
    uint64_t key, vm_counters[12], io_counters[6];
    struct guest_thread_info thread[];
};
_Static_assert(sizeof(struct guest_process_info)==0x100,"AMD64 SYSTEM_PROCESS_INFORMATION");
_Static_assert(sizeof(struct guest_thread_info)==0x50,"AMD64 SYSTEM_THREAD_INFORMATION");

static unsigned process_basename(const struct process *p)
{
    unsigned end=p->imagelen/sizeof(WCHAR), start=end;
    while (start && p->image[start-1]!='\\' && p->image[start-1]!='/') --start;
    return start;
}

static uint64_t process_record_size(const struct process *p,unsigned stride)
{
    uint64_t name=p->imagelen-process_basename(p)*sizeof(WCHAR);
    uint64_t threads=p->user_threads;
    return (sizeof(struct guest_process_info)+threads*stride+
            name+sizeof(WCHAR)+7)&~(uint64_t)7;
}

/* The caller copies this reply synchronously, before the next request. */
EXPORT("processSnapshot") unsigned process_snapshot(uint64_t base,unsigned capacity,unsigned extended)
{
    static unsigned char *buffer;
    static unsigned allocated;
    struct process *process;
    struct thread *thread;
    uint64_t total=0;
    unsigned offset=0;
    const unsigned stride=sizeof(struct guest_thread_info)+(extended ? 7*sizeof(uint64_t) : 0);

    LIST_FOR_EACH_ENTRY(process,&process_list,struct process,entry)
        total+=process_record_size(process,stride);
    if (total>INT_MAX) return STATUS_NO_MEMORY;
    result[0]=total;
    if (total>capacity) return STATUS_INFO_LENGTH_MISMATCH;
    if (total>allocated) {
        unsigned char *next=mem_alloc(total);
        if (!next) return STATUS_NO_MEMORY;
        free(buffer);
        buffer=next;
        allocated=total;
    }
    if (total) memset(buffer,0,total);
    LIST_FOR_EACH_ENTRY(process,&process_list,struct process,entry) {
        struct guest_process_info *p=(void *)(buffer+offset);
        const unsigned start=process_basename(process);
        unsigned name_offset=sizeof(*p)+process->user_threads*stride;
        unsigned size=process_record_size(process,stride);
        if (offset+size<total) p->next=size;
        p->created=process->start_time;
        p->threads=process->user_threads;
        p->priority=process->priority;
        p->pid=process->id;
        p->parent=process->parent_id;
        p->session=process->session_id;
        p->handles=get_handle_table_count(process);
        p->name=base+offset+name_offset;
        p->length=process->imagelen-start*sizeof(WCHAR);
        p->maximum=p->length<0xfffe ? p->length+sizeof(WCHAR) : p->length;
        if (p->length) memcpy(buffer+offset+name_offset,process->image+start,p->length);
        unsigned i=0;
        LIST_FOR_EACH_ENTRY(thread,&process->thread_list,struct thread,proc_entry) {
            if (thread->is_system) continue;
            if (i>=p->threads) return STATUS_INFO_LENGTH_MISMATCH;
            struct guest_thread_info *t=(void *)(buffer+offset+sizeof(*p)+i++*stride);
            t->created=thread->creation_time;
            t->pid=process->id;
            t->tid=thread->id;
            t->start=thread->entry_point;
            t->priority=get_effective_thread_priority(thread);
            t->base_priority=thread->base_priority;
            if (extended) {
                uint64_t *extra=(uint64_t *)(t+1);
                extra[2]=thread->entry_point;
                extra[3]=thread->teb;
            }
        }
        offset+=size;
    }
    result[1]=(uintptr_t)buffer;
    return STATUS_SUCCESS;
}
