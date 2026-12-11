/* Fast local bindings have a lifetime independent of the server session.
 * Wine's legacy binding API follows this same two-stage model. */
struct local_rpc_binding {
    struct local_rpc_binding *next;
    UUID object;
    RPC_BINDING_HANDLE_OPTIONS options;
    DWORD authentication_level,authentication_service;
    RPC_SECURITY_QOS qos;
    WCHAR endpoint[];
};

static SRWLOCK local_rpc_lock=SRWLOCK_INIT;
static struct local_rpc_binding *local_rpc_bindings;

static struct local_rpc_binding **find_local_rpc_binding(RPC_BINDING_HANDLE handle)
{
    struct local_rpc_binding **entry=&local_rpc_bindings;
    while (*entry && *entry!=handle) entry=&(*entry)->next;
    return entry;
}

RPC_STATUS RPC_ENTRY RpcBindingCreateW(RPC_BINDING_HANDLE_TEMPLATE *template,
    RPC_BINDING_HANDLE_SECURITY *security,RPC_BINDING_HANDLE_OPTIONS *options,RPC_BINDING_HANDLE *out)
{
    enum { local_protocol=3,object_uuid_valid=1,endpoint_limit=32767 };
    if (!out) return RPC_S_INVALID_ARG;
    *out=NULL;
    if (!template || template->Version!=1 || (template->Flags&~object_uuid_valid) || template->u1.Reserved ||
        (security && security->Version!=1) || (options && options->Version!=1))
        return RPC_S_INVALID_ARG;
    if (template->ProtocolSequence!=local_protocol || (template->NetworkAddress && *template->NetworkAddress) ||
        (security && (security->AuthIdentity || (security->ServerPrincName && *security->ServerPrincName))))
        return RPC_S_CANNOT_SUPPORT;

    SIZE_T length=0;
    if (template->StringEndpoint)
        while (length<endpoint_limit && template->StringEndpoint[length]) ++length;
    if (length==endpoint_limit) return RPC_S_INVALID_ENDPOINT_FORMAT;
    struct local_rpc_binding *binding=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,
        sizeof(*binding)+(length+1)*sizeof(WCHAR));
    if (!binding) return RPC_S_OUT_OF_MEMORY;
    if (template->Flags&object_uuid_valid) binding->object=template->ObjectUuid;
    if (options) binding->options=*options;
    if (security) {
        binding->authentication_level=security->AuthnLevel;
        binding->authentication_service=security->AuthnSvc;
        if (security->SecurityQos) binding->qos=*security->SecurityQos;
    }
    for (SIZE_T i=0;i<length;i++) binding->endpoint[i]=template->StringEndpoint[i];

    AcquireSRWLockExclusive(&local_rpc_lock);
    binding->next=local_rpc_bindings;
    local_rpc_bindings=binding;
    ReleaseSRWLockExclusive(&local_rpc_lock);
    *out=binding;
    return RPC_S_OK;
}

RPC_STATUS RPC_ENTRY RpcBindingBind(PRPC_ASYNC_STATE async,RPC_BINDING_HANDLE handle,RPC_IF_HANDLE specification)
{
    AcquireSRWLockShared(&local_rpc_lock);
    BOOL exists=*find_local_rpc_binding(handle)!=NULL;
    ReleaseSRWLockShared(&local_rpc_lock);
    if (!exists) return RPC_S_INVALID_BINDING;
    if (async) return RPC_S_CANNOT_SUPPORT;
    if (!specification) return RPC_S_INVALID_ARG;
    /* There is no ncalrpc server endpoint in the guest namespace. */
    return RPC_S_SERVER_UNAVAILABLE;
}

RPC_STATUS RPC_ENTRY RpcBindingFree(RPC_BINDING_HANDLE *handle)
{
    if (!handle) return RPC_S_INVALID_BINDING;
    AcquireSRWLockExclusive(&local_rpc_lock);
    struct local_rpc_binding **link=find_local_rpc_binding(*handle);
    struct local_rpc_binding *binding=*link;
    if (binding) {
        *link=binding->next;
        *handle=NULL;
    }
    ReleaseSRWLockExclusive(&local_rpc_lock);
    if (!binding) return RPC_S_INVALID_BINDING;
    HeapFree(GetProcessHeap(),0,binding);
    return RPC_S_OK;
}
