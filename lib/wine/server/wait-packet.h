/* Wait packets join Wine's signal and completion queues. A queued message
 * owns a packet reference until removal, even if its public handle closes. */
struct wait_completion_packet {
    struct object obj;
    struct list entry;
    struct object *target;
    /* The sync object alone cannot keep a pending Wine timer scheduled. */
    struct object *timer;
    struct completion *port;
    struct comp_msg *message;
    int queued;
};

static struct list wait_packets=LIST_INIT(wait_packets);
static const struct object_ops alpc_port_ops;
static const WCHAR wait_packet_name[]={'W','a','i','t','C','o','m','p','l','e','t','i','o','n','P','a','c','k','e','t'};
#define WAIT_PACKET_MODIFY_STATE 1u
#define WAIT_PACKET_ALL_ACCESS (STANDARD_RIGHTS_REQUIRED|SYNCHRONIZE|3u)
static struct type_descr wait_packet_type={
    {wait_packet_name,sizeof(wait_packet_name)}, WAIT_PACKET_ALL_ACCESS,
    {STANDARD_RIGHTS_READ,STANDARD_RIGHTS_WRITE|WAIT_PACKET_MODIFY_STATE,
     STANDARD_RIGHTS_EXECUTE|SYNCHRONIZE,WAIT_PACKET_ALL_ACCESS},
};

static void cancel_waiting_packet(struct wait_completion_packet *packet)
{
    list_remove(&packet->entry);
    struct object *target=packet->target;
    struct completion *port=packet->port;
    if (packet->timer) release_object(packet->timer);
    packet->timer=NULL;
    free(packet->message);
    packet->target=NULL;
    packet->port=NULL;
    packet->message=NULL;
    release_object(target);
    release_object(port);
}

static void destroy_wait_packet(struct object *object)
{
    struct wait_completion_packet *packet=(struct wait_completion_packet *)object;
    if (packet->target) cancel_waiting_packet(packet);
}

static const struct object_ops wait_packet_ops={
    .size=sizeof(struct wait_completion_packet), .type=&wait_packet_type, .destroy=destroy_wait_packet,
};

static void cancel_port_wait_packets(struct completion *port)
{
    struct wait_completion_packet *packet,*next;
    LIST_FOR_EACH_ENTRY_SAFE(packet,next,&wait_packets,struct wait_completion_packet,entry) {
        if (packet->port==port && packet->target) cancel_waiting_packet(packet);
    }
}

static void mark_completion_dequeued(struct comp_msg *message)
{
    if (message->packet) message->packet->queued=0;
}

static void dispose_completion_message(struct comp_msg *message)
{
    if (message && message->packet) {
        struct wait_completion_packet *packet=message->packet;
        list_remove(&packet->entry);
        packet->port=NULL;
        packet->message=NULL;
        packet->queued=0;
        if (packet->timer) release_object(packet->timer);
        packet->timer=NULL;
        release_object(packet);
    }
    free(message);
}

static void notify_wait_packets(struct object *target)
{
    struct wait_completion_packet *packet,*next;
    LIST_FOR_EACH_ENTRY_SAFE(packet,next,&wait_packets,struct wait_completion_packet,entry) {
        if (packet->target!=target) continue;
        if (!target->ops->signaled(target,NULL)) return;

        /* Event and semaphore satisfaction does not require an owning thread. */
        target->ops->satisfied(target,NULL);
        struct completion *port=packet->port;
        packet->target=NULL;
        packet->queued=1;
        grab_object(packet);
        packet->message->packet=packet;
        queue_completion_message(port,packet->message);
        release_object(target);
        release_object(port);
    }
}

EXPORT("createWaitPacket") unsigned create_wait_packet(unsigned tid,unsigned access,unsigned attrs)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    const unsigned generic=GENERIC_READ|GENERIC_WRITE|GENERIC_EXECUTE|GENERIC_ALL|MAXIMUM_ALLOWED;
    if (access&~(WAIT_PACKET_ALL_ACCESS|generic)) return STATUS_ACCESS_DENIED;
    struct object *obj=alloc_object(&wait_packet_ops);
    if (!obj) return get_error();
    result[0]=alloc_handle_no_access_check(current->process,obj,access,attrs);
    release_object(obj);
    return get_error();
}

EXPORT("associateWaitPacket") unsigned associate_wait_packet(unsigned tid,unsigned handle,unsigned port_handle,
    unsigned target_handle,uint64_t key,uint64_t value,unsigned status,uint64_t info)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    struct wait_completion_packet *packet=(struct wait_completion_packet *)
        get_handle_obj(current->process,handle,WAIT_PACKET_MODIFY_STATE,&wait_packet_ops);
    if (!packet) return get_error();
    if (packet->message) {
        release_object(packet);
        return STATUS_INVALID_PARAMETER_1;
    }
    struct completion *port=get_completion_obj(current->process,port_handle,IO_COMPLETION_MODIFY_STATE);
    if (!port) { release_object(packet); return get_error(); }
    struct object *object=get_handle_obj(current->process,target_handle,SYNCHRONIZE,NULL);
    struct object *target=NULL;
    if (object) {
        /* Waitable ALPC ports expose their receive readiness through the
         * same Wine auto/manual event sync as other supported wait targets. */
        const unsigned alpc_waitable_port=0x40000;
        const int waitable_alpc=object->ops==&alpc_port_ops &&
            (((struct alpc_port *)object)->flags&alpc_waitable_port);
        if (object->ops==&event_ops || object->ops==&semaphore_ops || object->ops==&timer_ops ||
            object->ops==&process_ops || object->ops==&thread_ops || waitable_alpc)
            target=get_obj_sync(object);
        else set_error(STATUS_NOT_SUPPORTED);
    }
    if (object && !target && !get_error()) set_error(STATUS_INVALID_HANDLE);
    if (target && target->ops!=&event_sync_ops && target->ops!=&semaphore_sync_ops) {
        release_object(target);
        target=NULL;
        set_error(STATUS_NOT_SUPPORTED);
    }
    struct comp_msg *message=target ? mem_alloc(sizeof(*message)) : NULL;
    if (message) {
        message->ckey=key;
        message->cvalue=value;
        message->status=status;
        message->information=info;
        packet->port=port;
        packet->target=target;
        packet->timer=object->ops==&timer_ops ? grab_object(object) : NULL;
        packet->message=message;
        list_add_tail(&wait_packets,&packet->entry);
        result[0]=!!target->ops->signaled(target,NULL);
        if (result[0]) notify_wait_packets(target);
    } else {
        if (target) release_object(target);
        release_object(port);
    }
    if (object) release_object(object);
    release_object(packet);
    return get_error();
}

EXPORT("cancelWaitPacket") unsigned cancel_wait_packet(unsigned tid,unsigned handle,unsigned remove_signaled)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    struct wait_completion_packet *packet=(struct wait_completion_packet *)
        get_handle_obj(current->process,handle,WAIT_PACKET_MODIFY_STATE,&wait_packet_ops);
    if (!packet) return get_error();
    unsigned status=STATUS_CANCELLED;
    if (packet->target) {
        cancel_waiting_packet(packet);
        status=STATUS_SUCCESS;
    } else if (packet->message) {
        status=STATUS_PENDING;
        if (packet->queued && remove_signaled) {
            struct completion *port=packet->port;
            list_remove(&packet->message->queue_entry);
            if (!--port->depth) reset_sync(port->sync);
            dispose_completion_message(packet->message);
            status=STATUS_SUCCESS;
        }
    }
    release_object(packet);
    return status;
}
