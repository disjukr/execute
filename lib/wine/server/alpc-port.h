/* Registered ALPC listener names are scoped to this Wine server. */
static struct list alpc_ports=LIST_INIT(alpc_ports);
static bool initialize_guest_alpc_port(struct object *,const void *);
static struct object *get_alpc_port_sync(struct object *);
static void disconnect_connected_alpc_port(struct alpc_port *);

static void unlink_alpc_port(struct alpc_port *port)
{
    if (port->name) {
        list_remove(&port->name_entry);
        free(port->name);
        port->name=NULL;
    }
}

static void destroy_guest_alpc_port(struct object *object)
{
    struct alpc_port *port=(struct alpc_port *)object;
    unlink_alpc_port(port);
    disconnect_connected_alpc_port(port);
    if (port->ready) release_object(port->ready);
    if (port->thread) release_object(port->thread);
}

static const struct object_ops alpc_port_ops={
    .size=sizeof(struct alpc_port),.type=&alpc_port_type,
    .init=initialize_guest_alpc_port,.get_sync=get_alpc_port_sync,.destroy=destroy_guest_alpc_port,
};

EXPORT("createAlpcPort") unsigned create_alpc_port(unsigned tid,unsigned attrs,unsigned flags,
                                                 uint64_t max_message,unsigned chars)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    if (attrs&~0x42u || chars>sizeof(guest_mutant_buffer)/sizeof(WCHAR) || flags&0x100000u)
        return STATUS_INVALID_PARAMETER;
    clear_error();
    if (chars) {
        static const WCHAR rpc[]=L"\\RPC Control\\", base[]=L"\\BaseNamedObjects\\";
        unsigned prefix_chars;
        if (chars>ARRAY_SIZE(rpc)-1 && mutant_name_equal(guest_mutant_buffer,rpc,ARRAY_SIZE(rpc)-1,attrs&0x40))
            prefix_chars=ARRAY_SIZE(rpc)-1;
        else if (chars>ARRAY_SIZE(base)-1 && mutant_name_equal(guest_mutant_buffer,base,ARRAY_SIZE(base)-1,attrs&0x40))
            prefix_chars=ARRAY_SIZE(base)-1;
        else return STATUS_OBJECT_PATH_NOT_FOUND;
        for (unsigned i=prefix_chars;i<chars;++i)
            if (!guest_mutant_buffer[i] || guest_mutant_buffer[i]=='\\' || guest_mutant_buffer[i]=='/')
                return STATUS_OBJECT_NAME_INVALID;
        struct alpc_port *existing;
        LIST_FOR_EACH_ENTRY(existing,&alpc_ports,struct alpc_port,name_entry)
            if (existing->name_chars==chars && mutant_name_equal(existing->name,guest_mutant_buffer,chars,attrs&0x40))
                return STATUS_OBJECT_NAME_COLLISION;
    }
    struct alpc_port *port=alloc_object(&alpc_port_ops);
    if (!port) return get_error();
    const struct alpc_port_init_data data={
        .type=CONNECTION_PORT,.flags=flags,.max_msg_len=max_message ? max_message : 65535,
    };
    if (!initialize_guest_alpc_port(&port->obj,&data)) { release_object(port); return get_error(); }
    if (chars) {
        port->name=mem_alloc(chars*sizeof(WCHAR));
        if (!port->name) { release_object(port); return get_error(); }
        memcpy(port->name,guest_mutant_buffer,chars*sizeof(WCHAR));
        port->name_chars=chars;
        list_add_tail(&alpc_ports,&port->name_entry);
    }
    result[0]=alloc_handle_no_access_check(current->process,port,ALPC_PORT_ALL_ACCESS,attrs&2);
    release_object(port);
    return get_error();
}

EXPORT("disconnectAlpcPort") unsigned disconnect_alpc_port(unsigned tid,unsigned handle,unsigned flags)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    if (flags&~1u) return STATUS_INVALID_PARAMETER;
    clear_error();
    struct alpc_port *port=(struct alpc_port *)get_handle_obj(current->process,handle,DELETE,&alpc_port_ops);
    if (!port) return get_error();
    const unsigned status=port->status==DISCONNECTED ? STATUS_PORT_DISCONNECTED : STATUS_SUCCESS;
    if (!status) disconnect_connected_alpc_port(port);
    release_object(port);
    return status;
}

EXPORT("queryAlpcPort") unsigned query_alpc_port(unsigned tid,unsigned handle)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    struct alpc_port *port=(struct alpc_port *)get_handle_obj(current->process,handle,ALPC_PORT_QUERY_STATE,&alpc_port_ops);
    if (!port) return get_error();
    result[0]=port->flags|(port->type==CONNECTION_PORT ? 0x20000 : 0);
    result[1]=port->sequence;
    result[2]=port->context;
    result[3]=port->context>>32;
    release_object(port);
    return STATUS_SUCCESS;
}

#include "alpc-transport.h"
