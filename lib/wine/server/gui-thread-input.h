/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Like Wine server/queue.c, share a thread_input across attached queues.
 * Keep every successful attachment so duplicate and reverse detaches work.
 * Only the server accesses the graph, including during thread shutdown. */

static void reset_attached_keys(struct thread_input *input)
{
    SHARED_WRITE_BEGIN(input->shared,input_shm_t) {
        memset((void *)shared->keystate,0,sizeof(shared->keystate));
        memset(input->desktop_keystate,0,sizeof(input->desktop_keystate));
        shared->keystate_serial=1;
    } SHARED_WRITE_END;
    sync_input_keystate(input);
}

static unsigned attach_input_queues(struct msg_queue *from,struct msg_queue *to)
{
    struct attachment *edge=mem_alloc(sizeof(*edge));
    if (!edge) return STATUS_NO_MEMORY;
    edge->queue_from=from;
    edge->queue_to=to;
    struct thread_input *old=from->input,*dest=to->input;
    list_add_tail(&old->attachments,&edge->entry);
    if (old==dest) return STATUS_SUCCESS;
    grab_object(old);
    LIST_FOR_EACH_ENTRY(edge,&old->attachments,struct attachment,entry) {
        assign_thread_input(edge->queue_from,dest);
        assign_thread_input(edge->queue_to,dest);
    }
    list_move_tail(&dest->attachments,&old->attachments);
    reset_attached_keys(dest);
    if (old->desktop->foreground_input==old) old->desktop->foreground_input=dest;
    release_object(old);
    return STATUS_SUCCESS;
}

/* Removing an edge splits the input only if there is no other path.
 * A queue can belong to multiple attachments without owning any HWNDs. */
static unsigned remove_input_attachment(struct attachment *removed)
{
    struct msg_queue *from=removed->queue_from,*to=removed->queue_to;
    struct thread_input *old=from->input,*dest=NULL;
    struct attachment *edge,*next;
    LIST_FOR_EACH_ENTRY(edge,&old->attachments,struct attachment,entry)
        edge->queue_from->input_mark=edge->queue_to->input_mark=0;
    from->input_mark=1;
    bool changed;
    do {
        changed=false;
        LIST_FOR_EACH_ENTRY(edge,&old->attachments,struct attachment,entry) {
            if (edge==removed || edge->queue_from->input_mark==edge->queue_to->input_mark) continue;
            edge->queue_from->input_mark=edge->queue_to->input_mark=1;
            changed=true;
        }
    } while (changed && !to->input_mark);
    if (!to->input_mark && !(dest=create_thread_input(old->desktop))) return STATUS_NO_MEMORY;
    list_remove(&removed->entry);
    free(removed);
    if (to->input_mark) return STATUS_SUCCESS;

    assign_thread_input(from,dest);
    LIST_FOR_EACH_ENTRY_SAFE(edge,next,&old->attachments,struct attachment,entry) {
        if (!edge->queue_from->input_mark) continue;
        assign_thread_input(edge->queue_from,dest);
        assign_thread_input(edge->queue_to,dest);
        list_remove(&edge->entry);
        list_add_tail(&dest->attachments,&edge->entry);
    }
    reset_attached_keys(old);
    reset_attached_keys(dest);
    if (dest->shared->active && old->desktop->foreground_input==old) old->desktop->foreground_input=dest;
    release_object(dest);
    return STATUS_SUCCESS;
}

static unsigned detach_input_queues(struct msg_queue *from,struct msg_queue *to)
{
    struct attachment *edge;
    LIST_FOR_EACH_ENTRY(edge,&from->input->attachments,struct attachment,entry) {
        if ((edge->queue_from==from && edge->queue_to==to) ||
            (edge->queue_from==to && edge->queue_to==from))
            return remove_input_attachment(edge);
    }
    return STATUS_INVALID_PARAMETER;
}

static void release_input_attachments(struct msg_queue *queue)
{
    /* Re-read queue->input after every split. On allocation failure at
     * shutdown we must still unlink the reference to the dying queue. */
    for (;;) {
        struct attachment *edge,*found=NULL;
        LIST_FOR_EACH_ENTRY(edge,&queue->input->attachments,struct attachment,entry) {
            if (edge->queue_from==queue || edge->queue_to==queue) { found=edge; break; }
        }
        if (!found) break;
        if (remove_input_attachment(found)) {
            list_remove(&found->entry);
            free(found);
        }
        transport_keys_changed();
    }
}

static struct thread *input_thread(unsigned tid)
{
    struct object *obj=get_ptid_entry(tid);
    return obj && obj->ops==&thread_ops ? (struct thread *)obj : NULL;
}

EXPORT("attachThreadInput") unsigned attach_guest_thread_input(unsigned caller,unsigned source,
                                                               unsigned target,unsigned attach)
{
    struct thread *from=input_thread(source),*to=input_thread(target),*thread=input_thread(caller);
    if (!thread || !from || !to || from==to) return STATUS_INVALID_PARAMETER;
    current=thread;
    clear_error();
    if ((from==current || to==current) && !current->queue &&
        (!start_display() || !init_thread_queue(current))) return STATUS_NO_MEMORY;
    if (!from->queue || !to->queue || from->queue->input->desktop!=to->queue->input->desktop)
        return STATUS_INVALID_PARAMETER;
    unsigned status=attach ? attach_input_queues(from->queue,to->queue)
                           : detach_input_queues(from->queue,to->queue);
    if (!status) transport_keys_changed();
    return status;
}
