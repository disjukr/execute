/* Fast local bindings have a lifetime independent of the server session.
 * Wine's legacy binding API follows this same two-stage model. */
struct local_rpc_binding {
    struct local_rpc_binding *next;
    UUID object;
    BOOL mapped;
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

static RPC_STATUS resolve_rpc_endpoint(struct local_rpc_binding *,RPC_IF_HANDLE);
static struct local_rpc_interface *match_local_interface(struct local_rpc_binding *,RPC_IF_HANDLE);

RPC_STATUS RPC_ENTRY RpcBindingBind(PRPC_ASYNC_STATE async,RPC_BINDING_HANDLE handle,RPC_IF_HANDLE specification)
{
    if (async) return RPC_S_CANNOT_SUPPORT;
    if (!specification) return RPC_S_INVALID_ARG;
    AcquireSRWLockExclusive(&local_rpc_lock);
    struct local_rpc_binding *binding=*find_local_rpc_binding(handle);
    RPC_STATUS status=resolve_rpc_endpoint(binding,specification);
    if (!status && !match_local_interface(binding,specification)) status=RPC_S_SERVER_UNAVAILABLE;
    ReleaseSRWLockExclusive(&local_rpc_lock);
    return status;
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

/* Reuse the same local binding object for legacy string and template APIs. */
static RPC_STATUS local_string_binding(UUID *object,RPC_WSTR protocol,RPC_WSTR address,
    RPC_WSTR endpoint,RPC_WSTR options,RPC_BINDING_HANDLE *out)
{
    if (!protocol || !*protocol) return RPC_S_INVALID_STRING_BINDING;
    if (lstrcmpiW(protocol,L"ncalrpc")) return RPC_S_PROTSEQ_NOT_SUPPORTED;
    if (options && *options) return RPC_S_CANNOT_SUPPORT;
    RPC_BINDING_HANDLE_TEMPLATE entry={0};
    entry.Version=1;
    entry.Flags=1;
    entry.ProtocolSequence=3;
    entry.ObjectUuid=*object;
    entry.NetworkAddress=address;
    entry.StringEndpoint=endpoint;
    return RpcBindingCreateW(&entry,NULL,NULL,out);
}

#include "wine-rpc-string-binding.inc"

RPC_STATUS RPC_ENTRY RpcBindingSetAuthInfoExW(RPC_BINDING_HANDLE handle,RPC_WSTR principal,
    ULONG level,ULONG service,RPC_AUTH_IDENTITY_HANDLE identity,ULONG authorization,RPC_SECURITY_QOS *qos)
{
    if (!handle) return RPC_S_INVALID_BINDING;
    if (identity || (principal && *principal) || (qos && qos->Version!=1) ||
        (authorization!=RPC_C_AUTHZ_NONE && authorization!=RPC_C_AUTHZ_DEFAULT))
        return RPC_S_CANNOT_SUPPORT;
    if (level>RPC_C_AUTHN_LEVEL_PKT_PRIVACY) return RPC_S_UNKNOWN_AUTHN_LEVEL;
    if (service!=RPC_C_AUTHN_NONE && service!=RPC_C_AUTHN_WINNT && service!=RPC_C_AUTHN_DEFAULT)
        return RPC_S_UNKNOWN_AUTHN_SERVICE;
    AcquireSRWLockExclusive(&local_rpc_lock);
    struct local_rpc_binding *binding=*find_local_rpc_binding(handle);
    if (binding) {
        binding->authentication_level=level;
        binding->authentication_service=service;
        binding->qos=qos ? *qos : (RPC_SECURITY_QOS){0};
    }
    ReleaseSRWLockExclusive(&local_rpc_lock);
    return binding ? RPC_S_OK : RPC_S_INVALID_BINDING;
}

RPC_STATUS RPC_ENTRY RpcEpResolveBinding(RPC_BINDING_HANDLE handle,RPC_IF_HANDLE spec)
{
    if (!spec) return RPC_S_INVALID_ARG;
    AcquireSRWLockExclusive(&local_rpc_lock);
    RPC_STATUS status=resolve_rpc_endpoint(*find_local_rpc_binding(handle),spec);
    ReleaseSRWLockExclusive(&local_rpc_lock);
    return status;
}
