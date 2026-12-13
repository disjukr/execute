/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A software submission can finish before the client queues a CPU event.
 * Retain the event objects, never guest handle numbers that can be reused. */
struct warp_notification {
    struct warp_notification *next;
    struct event *event;
};
struct warp_batch {
    struct list entry;
    struct process *owner;
    unsigned serial;
    struct event *completion;
    struct warp_notification *notifications;
};
static struct list warp_batches=LIST_INIT(warp_batches);

static unsigned track_warp_batch(struct guest_process *owner,struct event *event,unsigned *serial)
{
    if (owner->warp_serial==UINT32_MAX) return STATUS_INTEGER_OVERFLOW;
    struct warp_batch *batch=mem_alloc(sizeof(*batch));
    if (!batch) return STATUS_NO_MEMORY;
    *serial=batch->serial=++owner->warp_serial;
    batch->owner=&owner->process;
    batch->completion=(struct event *)grab_object(event);
    batch->notifications=NULL;
    list_add_tail(&warp_batches,&batch->entry);
    return STATUS_SUCCESS;
}

static unsigned enqueue_warp_event(struct process *owner,unsigned handle,unsigned serial)
{
    struct event *event=get_event_obj(owner,handle,EVENT_MODIFY_STATE);
    if (!event) return get_error();
    struct warp_batch *batch;
    LIST_FOR_EACH_ENTRY(batch,&warp_batches,struct warp_batch,entry) {
        if (batch->owner!=owner || batch->serial!=serial) continue;
        struct warp_notification *item=mem_alloc(sizeof(*item));
        if (!item) { release_object(event); return STATUS_NO_MEMORY; }
        item->event=event;
        item->next=batch->notifications;
        batch->notifications=item;
        return STATUS_SUCCESS;
    }
    set_event(event);
    release_object(event);
    return STATUS_SUCCESS;
}

static void finish_warp_batch(struct warp_batch *batch,int signal)
{
    list_remove(&batch->entry);
    release_object(batch->completion);
    while (batch->notifications) {
        struct warp_notification *item=batch->notifications;
        batch->notifications=item->next;
        if (signal) set_event(item->event);
        release_object(item->event);
        free(item);
    }
    free(batch);
}

static void complete_warp_batches(struct object *target)
{
    if (target->ops!=&event_sync_ops || !((struct event_sync *)target)->signaled) return;
    struct warp_batch *batch;
    /* Signalling a notification can wake another batch and mutate the list. */
    for (;;) {
        LIST_FOR_EACH_ENTRY(batch,&warp_batches,struct warp_batch,entry)
            if (batch->completion->sync==target) break;
        if (&batch->entry==&warp_batches) return;
        finish_warp_batch(batch,1);
    }
}

static void destroy_guest_process(struct object *object)
{
    struct warp_batch *batch,*next;
    LIST_FOR_EACH_ENTRY_SAFE(batch,next,&warp_batches,struct warp_batch,entry)
        if (batch->owner==(struct process *)object) finish_warp_batch(batch,0);
    struct guest_process *owner=(struct guest_process *)object;
    for (unsigned i=0;i<COMPOSITION_CHANNEL_LIMIT;i++)
        if (owner->commit_events[i]) release_object(owner->commit_events[i]);
    process_destroy(object);
}
