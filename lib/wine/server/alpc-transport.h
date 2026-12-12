/* Scoped ALPC messages use a Wine sync object per port. The server owns all
 * pending connection requests and packet bytes; no guest pointer is retained. */
struct alpc_wire_header {
    uint16_t data_length,total_length,type,data_offset;
    uint64_t process_id,thread_id;
    uint32_t message_id,padding;
    uint64_t client_view;
};

struct queued_alpc_message {
    struct list entry;
    struct alpc_wire_header header;
    unsigned char data[];
};

/* A synchronous reply belongs to its caller. Signalling the public port
 * also wakes unrelated dispatchers which then wait for a nonexistent packet. */
struct alpc_call {
    struct list entry;
    unsigned id,tid;
    struct object *ready;
    struct queued_alpc_message *reply;
};

static void free_alpc_call(struct alpc_call *call)
{
    list_remove(&call->entry);
    release_object(call->ready);
    free(call->reply);
    free(call);
}

_Static_assert(sizeof(struct alpc_wire_header)==40,"AMD64 ALPC message header");

enum { ALPC_REQUEST=1, ALPC_REPLY=2, ALPC_DATAGRAM=3, ALPC_CONNECT_REQUEST=10, MAX_PORT_MESSAGES=64, ALPC_BUFFER_SIZE=65535 };
static unsigned next_alpc_message=1;
static union { struct alpc_wire_header header; unsigned char bytes[ALPC_BUFFER_SIZE]; } alpc_buffer;
EXPORT("alpcMessageBuffer") void *alpc_message_buffer(void) { return &alpc_buffer; }

static struct alpc_port *alpc_message_source(struct alpc_port *port)
{
    if (port->message_count) return port;
    struct alpc_port *child;
    LIST_FOR_EACH_ENTRY(child,&port->children,struct alpc_port,child_entry)
        if (child->message_count) return child;
    return NULL;
}

static void unlink_alpc_child(struct alpc_port *port)
{
    struct alpc_port *parent=port->parent;
    if (!parent) return;
    list_remove(&port->child_entry);
    port->parent=NULL;
    if (!alpc_message_source(parent)) reset_sync(parent->ready);
}

static void erase_alpc_message(struct alpc_port *port,struct queued_alpc_message *message)
{
    list_remove(&message->entry);
    --port->message_count;
    free(message);
    if (!alpc_message_source(port)) reset_sync(port->ready);
    if (port->parent && !alpc_message_source(port->parent)) reset_sync(port->parent->ready);
}

static void drain_alpc_messages(struct alpc_port *port)
{
    while (!list_empty(&port->calls)) {
        struct alpc_call *call=LIST_ENTRY(list_head(&port->calls),struct alpc_call,entry);
        signal_sync(call->ready);
        free_alpc_call(call);
    }
    while (!list_empty(&port->messages))
        erase_alpc_message(port,LIST_ENTRY(list_head(&port->messages),struct queued_alpc_message,entry));
}

static void detach_alpc_connection(struct alpc_port *client)
{
    if (!client->listener) return;
    struct alpc_port *listener=client->listener;
    struct queued_alpc_message *message,*next;
    LIST_FOR_EACH_ENTRY_SAFE(message,next,&listener->messages,struct queued_alpc_message,entry) {
        if (message->header.type==ALPC_CONNECT_REQUEST && message->header.message_id==client->connection_id) {
            erase_alpc_message(listener,message);
            break;
        }
    }
    list_remove(&client->pending_entry);
    client->listener=NULL;
}

static void disconnect_connected_alpc_port(struct alpc_port *port)
{
    if (!port->ready || port->status==DISCONNECTED) return;
    detach_alpc_connection(port);
    unlink_alpc_child(port);
    while (!list_empty(&port->children))
        unlink_alpc_child(LIST_ENTRY(list_head(&port->children),struct alpc_port,child_entry));
    struct alpc_port *pending,*next;
    LIST_FOR_EACH_ENTRY_SAFE(pending,next,&port->pending,struct alpc_port,pending_entry) {
        detach_alpc_connection(pending);
        pending->status=REFUSED;
        signal_sync(pending->ready);
    }
    if (port->peer) {
        struct alpc_port *peer=port->peer;
        unlink_alpc_child(peer);
        port->peer=peer->peer=NULL;
        peer->status=DISCONNECTED;
        drain_alpc_messages(peer);
        signal_sync(peer->ready);
    }
    port->status=DISCONNECTED;
    drain_alpc_messages(port);
    signal_sync(port->ready);
}

static bool initialize_guest_alpc_port(struct object *object,const void *args)
{
    struct alpc_port *port=(struct alpc_port *)object;
    list_init(&port->messages);
    list_init(&port->calls);
    list_init(&port->pending);
    list_init(&port->children);
    if (!alpc_port_init(object,args)) return false;
    return !!(port->ready=create_internal_sync(1,0));
}

static struct object *get_alpc_port_sync(struct object *object)
{
    struct alpc_port *port=(struct alpc_port *)object;
    return grab_object(port->ready);
}

static unsigned queue_alpc_message(struct alpc_port *receiver,unsigned type,unsigned id,unsigned size)
{
    if (size<sizeof(struct alpc_wire_header) || size>ALPC_BUFFER_SIZE || size>receiver->max_msg_len)
        return STATUS_PORT_MESSAGE_TOO_LONG;
    unsigned data_size=size-sizeof(struct alpc_wire_header);
    if (alpc_buffer.header.data_length!=data_size || alpc_buffer.header.total_length!=size ||
        alpc_buffer.header.data_offset) return STATUS_INVALID_PARAMETER;
    if (receiver->message_count>=MAX_PORT_MESSAGES) return STATUS_QUOTA_EXCEEDED;
    struct queued_alpc_message *message=mem_alloc(sizeof(*message)+data_size);
    if (!message) return get_error();
    message->header=(struct alpc_wire_header){
        .data_length=data_size,.total_length=size,.type=type,
        .process_id=current->process->id,.thread_id=current->id,.message_id=id,
    };
    memcpy(message->data,alpc_buffer.bytes+sizeof(struct alpc_wire_header),data_size);
    if (type==ALPC_REPLY) {
        struct alpc_call *call;
        LIST_FOR_EACH_ENTRY(call,&receiver->calls,struct alpc_call,entry) {
            if (call->id!=id) continue;
            call->reply=message;
            signal_sync(call->ready);
            return STATUS_SUCCESS;
        }
    }
    list_add_tail(&receiver->messages,&message->entry);
    ++receiver->message_count;
    signal_sync(receiver->ready);
    if (receiver->parent) signal_sync(receiver->parent->ready);
    return STATUS_SUCCESS;
}

static struct alpc_port *new_alpc_peer(const struct alpc_port *listener,uint64_t maximum)
{
    struct alpc_port *port=alloc_object(&alpc_port_ops);
    if (!port) return NULL;
    const struct alpc_port_init_data args={
        .type=COMMUNICATION_PORT,.flags=listener->flags,
        .max_msg_len=maximum<listener->max_msg_len ? maximum : listener->max_msg_len,
    };
    if (!initialize_guest_alpc_port(&port->obj,&args)) {
        release_object(port);
        return NULL;
    }
    return port;
}

EXPORT("connectAlpcPort") unsigned connect_alpc_port(unsigned tid,unsigned chars,unsigned attrs,unsigned length,
                                                    uint64_t maximum,unsigned identify)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    if (!chars || chars>sizeof(guest_mutant_buffer)/sizeof(WCHAR)) return STATUS_OBJECT_NAME_INVALID;
    struct alpc_port *candidate,*listener=NULL;
    LIST_FOR_EACH_ENTRY(candidate,&alpc_ports,struct alpc_port,name_entry) {
        if (candidate->name_chars==chars && mutant_name_equal(candidate->name,guest_mutant_buffer,chars,attrs&0x40)) {
            listener=candidate;
            break;
        }
    }
    if (!listener) return STATUS_OBJECT_NAME_NOT_FOUND;
    /* Resolve a missing name before checking the server identity. Guest
     * listeners cannot satisfy a requested server security descriptor. */
    if (identify&2) return STATUS_NOT_SUPPORTED;
    if (listener->status==DISCONNECTED) return STATUS_PORT_DISCONNECTED;
    struct alpc_port *client=new_alpc_peer(listener,maximum);
    if (!client) return get_error();
    obj_handle_t handle=alloc_handle_no_access_check(current->process,client,ALPC_PORT_ALL_ACCESS,attrs&2);
    unsigned status=get_error();
    if (handle) {
        client->connection_id=next_alpc_message++;
        client->allow_identification=identify;
        status=queue_alpc_message(listener,ALPC_CONNECT_REQUEST,client->connection_id,length);
        if (!status) {
            client->listener=listener;
            list_add_tail(&listener->pending,&client->pending_entry);
        } else close_handle(current->process,handle);
    }
    result[0]=status ? 0 : handle;
    release_object(client);
    return status;
}

static struct alpc_port *pending_alpc_client(struct alpc_port *listener)
{
    if (listener->type!=CONNECTION_PORT || listener->status==DISCONNECTED ||
        alpc_buffer.header.type!=ALPC_CONNECT_REQUEST) return NULL;
    struct alpc_port *candidate;
    LIST_FOR_EACH_ENTRY(candidate,&listener->pending,struct alpc_port,pending_entry) {
        if (candidate->connection_id==alpc_buffer.header.message_id &&
            candidate->thread->process->id==alpc_buffer.header.process_id &&
            candidate->thread->id==alpc_buffer.header.thread_id) return candidate;
    }
    return NULL;
}

/* The guest has one desktop identity. Only a pending connection from this
 * process can supply its identification token to the receiving thread. */
EXPORT("identifyAlpcClient") unsigned identify_alpc_client(unsigned tid,unsigned handle)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    struct alpc_port *listener=(struct alpc_port *)get_handle_obj(current->process,handle,
                                                                  ALPC_PORT_QUERY_STATE,&alpc_port_ops);
    if (!listener) return get_error();
    struct alpc_port *client=pending_alpc_client(listener);
    unsigned status=STATUS_REPLY_MESSAGE_MISMATCH;
    if (client) status=client->allow_identification && client->thread->process==current->process ?
        STATUS_SUCCESS : STATUS_ACCESS_DENIED;
    release_object(listener);
    return status;
}

EXPORT("acceptAlpcPort") unsigned accept_alpc_port(unsigned tid,unsigned listener_handle,
                                                 unsigned attrs,unsigned accept,uint64_t context,uint64_t maximum)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    struct alpc_port *listener=(struct alpc_port *)get_handle_obj(current->process,listener_handle,
                                                                   ALPC_PORT_QUERY_STATE,&alpc_port_ops);
    if (!listener) return get_error();
    unsigned status=STATUS_SUCCESS;
    obj_handle_t handle=0;
    struct alpc_port *client=pending_alpc_client(listener);
    if (!client) status=STATUS_INVALID_PARAMETER;
    else if (!accept) {
        detach_alpc_connection(client);
        client->status=REFUSED;
        signal_sync(client->ready);
    } else {
        struct alpc_port *port=new_alpc_peer(listener,maximum);
        if (port) {
            handle=alloc_handle_no_access_check(current->process,port,ALPC_PORT_ALL_ACCESS,attrs&2);
            if (handle) {
                detach_alpc_connection(client);
                client->peer=port;
                port->peer=client;
                client->status=port->status=CONNECTED;
                port->context=context;
                port->parent=listener;
                list_add_tail(&listener->children,&port->child_entry);
                signal_sync(client->ready);
            }
            release_object(port);
        }
        status=get_error();
    }
    result[0]=handle;
    release_object(listener);
    return status;
}

EXPORT("finishAlpcConnect") unsigned finish_alpc_connect(unsigned tid,unsigned handle)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    struct alpc_port *port=(struct alpc_port *)get_handle_obj(current->process,handle,0,&alpc_port_ops);
    if (!port) return get_error();
    unsigned status=STATUS_PORT_CONNECTION_REFUSED;
    if (port->status==CONNECTED) {
        if (!port->message_count) reset_sync(port->ready);
        alpc_buffer.header=(struct alpc_wire_header){
            .total_length=sizeof(struct alpc_wire_header),.type=ALPC_REPLY,
            .process_id=port->peer->thread->process->id,.thread_id=port->peer->thread->id,
            .message_id=port->connection_id,
        };
        status=STATUS_SUCCESS;
    }
    release_object(port);
    return status;
}

EXPORT("sendAlpcMessage") unsigned send_alpc_message(unsigned tid,unsigned handle,unsigned flags,unsigned length)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    struct alpc_port *port=(struct alpc_port *)get_handle_obj(current->process,handle,0,&alpc_port_ops);
    if (!port) return get_error();
    unsigned status;
    if (port->type==CONNECTION_PORT && !alpc_buffer.header.message_id && !(flags&ALPC_MSGFLG_SYNC_REQUEST)) {
        /* A listener can post a datagram to its own queue without a client id. */
        status=queue_alpc_message(port,ALPC_DATAGRAM,next_alpc_message++,length);
    } else if (flags&ALPC_MSGFLG_REPLY_MESSAGE) {
        unsigned id=alpc_buffer.header.message_id;
        struct alpc_port *sender=port;
        if (port->type==CONNECTION_PORT) {
            struct alpc_port *child;
            LIST_FOR_EACH_ENTRY(child,&port->children,struct alpc_port,child_entry) {
                if (child->reply_to==id) { sender=child; break; }
            }
        }
        if (!sender->reply_to || id!=sender->reply_to)
            status=STATUS_REPLY_MESSAGE_MISMATCH;
        else if (!sender->peer) status=STATUS_PORT_DISCONNECTED;
        else {
            status=queue_alpc_message(sender->peer,ALPC_REPLY,sender->reply_to,length);
            if (!status) sender->reply_to=0;
        }
    } else if (!port->peer) status=STATUS_PORT_DISCONNECTED;
    else if (flags&ALPC_MSGFLG_SYNC_REQUEST) {
        struct alpc_call *call=mem_alloc(sizeof(*call));
        if (!call) status=STATUS_NO_MEMORY;
        else if (!(call->ready=create_internal_sync(1,0))) {
            free(call);
            status=STATUS_NO_MEMORY;
        } else {
            call->tid=tid;
            call->id=next_alpc_message++;
            call->reply=NULL;
            list_add_tail(&port->calls,&call->entry);
            status=queue_alpc_message(port->peer,ALPC_REQUEST,call->id,length);
            if (status) free_alpc_call(call);
        }
    } else status=queue_alpc_message(port->peer,ALPC_REQUEST,next_alpc_message++,length);
    release_object(port);
    return status;
}

EXPORT("waitAlpcReply") unsigned wait_alpc_reply(unsigned tid,unsigned handle,int64_t timeout)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    struct alpc_port *port=(struct alpc_port *)get_handle_obj(current->process,handle,0,&alpc_port_ops);
    if (!port) return get_error();
    unsigned status=STATUS_PORT_DISCONNECTED;
    struct alpc_call *call;
    LIST_FOR_EACH_ENTRY(call,&port->calls,struct alpc_call,entry) {
        if (call->tid!=tid) continue;
        obj_handle_t event=alloc_handle_no_access_check(current->process,call->ready,SYNCHRONIZE,0);
        if (event) {
            union select_op op={.wait={.op=SELECT_WAIT_ALL,.handles={event}}};
            select_on(&op,offsetof(union select_op,wait.handles)+sizeof(event),1,0,timeout_to_abstime(timeout));
            status=get_error();
            close_handle(current->process,event);
        } else status=get_error();
        break;
    }
    release_object(port);
    return status;
}

static unsigned copy_alpc_result(struct alpc_port *source,struct queued_alpc_message *message,unsigned capacity)
{
    result[0]=message->header.total_length;
    if (capacity<result[0]) return STATUS_BUFFER_TOO_SMALL;
    alpc_buffer.header=message->header;
    memcpy(alpc_buffer.bytes+sizeof(struct alpc_wire_header),message->data,message->header.data_length);
    if (message->header.type==ALPC_REQUEST) source->reply_to=message->header.message_id;
    result[1]=source->context;
    result[2]=source->context>>32;
    result[3]=++source->sequence;
    return STATUS_SUCCESS;
}

EXPORT("receiveAlpcMessage") unsigned receive_alpc_message(unsigned tid,unsigned handle,unsigned capacity,
                                                          unsigned sync,unsigned error)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    struct alpc_port *port=(struct alpc_port *)get_handle_obj(current->process,handle,0,&alpc_port_ops);
    if (!port) return get_error();
    unsigned status=STATUS_PENDING;
    result[0]=0;
    struct alpc_port *source=alpc_message_source(port);
    if (port->status==DISCONNECTED) status=STATUS_PORT_DISCONNECTED;
    else if (port->status==REFUSED) status=STATUS_PORT_CONNECTION_REFUSED;
    else if (sync) {
        struct alpc_call *call;
        status=error ? error : STATUS_PORT_DISCONNECTED;
        LIST_FOR_EACH_ENTRY(call,&port->calls,struct alpc_call,entry) {
            if (call->tid!=tid) continue;
            struct queued_alpc_message *message=call->reply;
            if (message && !error) status=copy_alpc_result(port,message,capacity);
            free_alpc_call(call);
            break;
        }
    } else if (source) {
        struct queued_alpc_message *message=LIST_ENTRY(list_head(&source->messages),struct queued_alpc_message,entry);
        status=copy_alpc_result(source,message,capacity);
        if (!status) erase_alpc_message(source,message);
    }
    release_object(port);
    return status;
}
