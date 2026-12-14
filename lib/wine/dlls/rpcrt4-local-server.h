/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Local RPC server state for a single guest process. No host endpoint
 * mapper or network listener participates in this namespace. */
struct local_rpc_interface {
    struct local_rpc_interface *next;
    RPC_SERVER_INTERFACE *spec;
    UUID manager;
    RPC_MGR_EPV *epv;
    RPC_IF_CALLBACK_FN *callback;
    unsigned flags,limit,active;
};

struct local_rpc_endpoint {
    struct local_rpc_endpoint *next;
    RPC_SYNTAX_IDENTIFIER id;
    UUID object;
};

static struct local_rpc_interface *rpc_interfaces;
static struct local_rpc_endpoint *rpc_endpoints;
static WCHAR rpc_endpoint[37];
static BOOL rpc_listening;
static CONDITION_VARIABLE rpc_changed=CONDITION_VARIABLE_INIT;

static BOOL rpc_same_uuid(const UUID *a,const UUID *b)
{
    if (a->Data1!=b->Data1 || a->Data2!=b->Data2 || a->Data3!=b->Data3) return FALSE;
    for (int i=0;i<8;++i) if (a->Data4[i]!=b->Data4[i]) return FALSE;
    return TRUE;
}

static BOOL rpc_same_interface(const RPC_SYNTAX_IDENTIFIER *a,const RPC_SYNTAX_IDENTIFIER *b)
{
    return rpc_same_uuid(&a->SyntaxGUID,&b->SyntaxGUID) &&
        a->SyntaxVersion.MajorVersion==b->SyntaxVersion.MajorVersion &&
        a->SyntaxVersion.MinorVersion==b->SyntaxVersion.MinorVersion;
}

RPC_STATUS RPC_ENTRY RpcBindingInqObject(RPC_BINDING_HANDLE handle,UUID *object)
{
    if (!object) return RPC_S_INVALID_ARG;
    AcquireSRWLockShared(&local_rpc_lock);
    struct local_rpc_binding *binding=*find_local_rpc_binding(handle);
    if (binding) *object=binding->object;
    ReleaseSRWLockShared(&local_rpc_lock);
    return binding ? RPC_S_OK : RPC_S_INVALID_BINDING;
}

RPC_STATUS RPC_ENTRY I_RpcBindingInqTransportType(RPC_BINDING_HANDLE handle,unsigned *type)
{
    UUID object;
    if (!type) return RPC_S_INVALID_ARG;
    RPC_STATUS status=RpcBindingInqObject(handle,&object);
    if (!status) *type=TRANSPORT_TYPE_LPC;
    return status;
}

RPC_STATUS RPC_ENTRY RpcServerUseProtseqW(RPC_WSTR protocol,unsigned calls,void *security)
{
    if (!protocol || !*protocol) return RPC_S_INVALID_RPC_PROTSEQ;
    if (lstrcmpiW(protocol,L"ncalrpc")) return RPC_S_PROTSEQ_NOT_SUPPORTED;
    if (security) return RPC_S_CANNOT_SUPPORT;
    UUID uuid;
    RPC_STATUS status=UuidCreate(&uuid);
    if (status && status!=RPC_S_UUID_LOCAL_ONLY) return status;
    RPC_WSTR name=NULL;
    status=UuidToStringW(&uuid,&name);
    if (status) return status;
    AcquireSRWLockExclusive(&local_rpc_lock);
    if (!rpc_endpoint[0]) for (unsigned i=0;i<37;++i) rpc_endpoint[i]=name[i];
    ReleaseSRWLockExclusive(&local_rpc_lock);
    RpcStringFreeW(&name);
    return RPC_S_OK;
}

RPC_STATUS RPC_ENTRY RpcServerInqBindings(RPC_BINDING_VECTOR **out)
{
    if (!out) return RPC_S_INVALID_ARG;
    *out=NULL;
    AcquireSRWLockShared(&local_rpc_lock);
    BOOL available=rpc_endpoint[0]!=0;
    ReleaseSRWLockShared(&local_rpc_lock);
    if (!available) return RPC_S_NO_BINDINGS;
    RPC_BINDING_VECTOR *vector=malloc(sizeof(*vector));
    if (!vector) return RPC_S_OUT_OF_MEMORY;
    vector->Count=1;
    RPC_STATUS status=local_string_binding(&uuid_nil,L"ncalrpc",NULL,rpc_endpoint,NULL,&vector->BindingH[0]);
    if (!status) *out=vector;
    else { free(vector); }
    return status;
}

RPC_STATUS RPC_ENTRY RpcServerRegisterIfEx(RPC_IF_HANDLE spec,UUID *manager,RPC_MGR_EPV *epv,
                                            unsigned flags,unsigned limit,RPC_IF_CALLBACK_FN *callback)
{
    RPC_SERVER_INTERFACE *server=spec;
    if (!server || server->Length<sizeof(*server)) return RPC_S_INVALID_ARG;
    if (!manager) manager=&uuid_nil;
    struct local_rpc_interface *entry=malloc(sizeof(*entry));
    if (!entry) return RPC_S_OUT_OF_MEMORY;
    *entry=(struct local_rpc_interface){NULL,server,*manager,epv ? epv : server->DefaultManagerEpv,
                                        callback,flags,limit,0};
    AcquireSRWLockExclusive(&local_rpc_lock);
    for (struct local_rpc_interface *p=rpc_interfaces;p;p=p->next)
        if (rpc_same_interface(&p->spec->InterfaceId,&server->InterfaceId) && rpc_same_uuid(&p->manager,manager)) {
            ReleaseSRWLockExclusive(&local_rpc_lock);
            free(entry);
            return RPC_S_TYPE_ALREADY_REGISTERED;
        }
    entry->next=rpc_interfaces;
    rpc_interfaces=entry;
    ReleaseSRWLockExclusive(&local_rpc_lock);
    return RPC_S_OK;
}

RPC_STATUS RPC_ENTRY RpcServerUnregisterIf(RPC_IF_HANDLE spec,UUID *manager,unsigned wait)
{
    RPC_SERVER_INTERFACE *server=spec;
    RPC_STATUS status=RPC_S_UNKNOWN_IF;
    AcquireSRWLockExclusive(&local_rpc_lock);
    struct local_rpc_interface **link=&rpc_interfaces;
    while (*link) {
        struct local_rpc_interface *entry=*link;
        if ((server && !rpc_same_interface(&entry->spec->InterfaceId,&server->InterfaceId)) ||
            (manager && !rpc_same_uuid(&entry->manager,manager))) {
            link=&entry->next;
            continue;
        }
        if (entry->active && !wait) { status=RPC_S_CALL_IN_PROGRESS; break; }
        *link=entry->next;
        while (entry->active)
            SleepConditionVariableSRW(&rpc_changed,&local_rpc_lock,INFINITE,0);
        free(entry);
        status=RPC_S_OK;
        link=&rpc_interfaces;
    }
    ReleaseSRWLockExclusive(&local_rpc_lock);
    return status;
}

RPC_STATUS RPC_ENTRY RpcServerUnregisterIfEx(RPC_IF_HANDLE spec,UUID *manager,int rundown)
{
    return RpcServerUnregisterIf(spec,manager,TRUE);
}

RPC_STATUS RPC_ENTRY RpcServerListen(unsigned minimum,unsigned maximum,unsigned dont_wait)
{
    RPC_STATUS status=RPC_S_OK;
    AcquireSRWLockExclusive(&local_rpc_lock);
    if (!rpc_endpoint[0]) status=RPC_S_NO_PROTSEQS_REGISTERED;
    else if (minimum>maximum) status=RPC_S_MAX_CALLS_TOO_SMALL;
    else if (rpc_listening) status=RPC_S_ALREADY_LISTENING;
    else {
        rpc_listening=TRUE;
        while (!dont_wait && rpc_listening)
            SleepConditionVariableSRW(&rpc_changed,&local_rpc_lock,INFINITE,0);
    }
    ReleaseSRWLockExclusive(&local_rpc_lock);
    return status;
}

RPC_STATUS RPC_ENTRY RpcMgmtStopServerListening(RPC_BINDING_HANDLE handle)
{
    if (handle) return RPC_S_CANNOT_SUPPORT;
    AcquireSRWLockExclusive(&local_rpc_lock);
    RPC_STATUS status=rpc_listening ? RPC_S_OK : RPC_S_NOT_LISTENING;
    rpc_listening=FALSE;
    WakeAllConditionVariable(&rpc_changed);
    ReleaseSRWLockExclusive(&local_rpc_lock);
    return status;
}

static RPC_STATUS rpc_map_endpoint(RPC_IF_HANDLE spec,RPC_BINDING_VECTOR *bindings,
                                    UUID_VECTOR *objects,BOOL remove)
{
    RPC_SERVER_INTERFACE *server=spec;
    if (!server || !bindings || !bindings->Count || (objects && !objects->Count)) return RPC_S_INVALID_ARG;
    RPC_STATUS status=RPC_S_OK;
    AcquireSRWLockExclusive(&local_rpc_lock);
    for (unsigned i=0;i<bindings->Count;++i) {
        struct local_rpc_binding *b=*find_local_rpc_binding(bindings->BindingH[i]);
        if (!b || !rpc_endpoint[0] || lstrcmpiW(b->endpoint,rpc_endpoint)) {
            status=RPC_S_INVALID_BINDING;
            goto done;
        }
    }
    for (unsigned i=0;i<(objects ? objects->Count : 1);++i) {
        UUID *object=objects ? objects->Uuid[i] : &uuid_nil;
        if (!object) { status=RPC_S_INVALID_ARG; break; }
        struct local_rpc_endpoint **link=&rpc_endpoints;
        while (*link && (!rpc_same_uuid(&(*link)->object,object) ||
                         !rpc_same_interface(&(*link)->id,&server->InterfaceId))) link=&(*link)->next;
        if (remove) {
            struct local_rpc_endpoint *entry=*link;
            if (!entry) { status=EPT_S_NOT_REGISTERED; break; }
            *link=entry->next;
            free(entry);
        } else if (!*link) {
            struct local_rpc_endpoint *entry=malloc(sizeof(*entry));
            if (!entry) { status=RPC_S_OUT_OF_MEMORY; break; }
            *entry=(struct local_rpc_endpoint){NULL,server->InterfaceId,*object};
            *link=entry;
        }
    }
done:
    ReleaseSRWLockExclusive(&local_rpc_lock);
    return status;
}

RPC_STATUS RPC_ENTRY RpcEpRegisterW(RPC_IF_HANDLE spec,RPC_BINDING_VECTOR *bindings,UUID_VECTOR *objects,RPC_WSTR text)
{
    return rpc_map_endpoint(spec,bindings,objects,FALSE);
}

RPC_STATUS RPC_ENTRY RpcEpUnregister(RPC_IF_HANDLE spec,RPC_BINDING_VECTOR *bindings,UUID_VECTOR *objects)
{
    return rpc_map_endpoint(spec,bindings,objects,TRUE);
}

static RPC_STATUS resolve_rpc_endpoint(struct local_rpc_binding *binding,RPC_IF_HANDLE spec)
{
    if (!binding) return RPC_S_INVALID_BINDING;
    if (binding->endpoint[0] || binding->mapped) return RPC_S_OK;
    RPC_CLIENT_INTERFACE *client=spec;
    for (struct local_rpc_endpoint *p=rpc_endpoints;p;p=p->next)
        if (rpc_same_interface(&p->id,&client->InterfaceId) && rpc_same_uuid(&p->object,&binding->object)) {
            binding->mapped=TRUE;
            return RPC_S_OK;
        }
    return EPT_S_NOT_REGISTERED;
}

static struct local_rpc_interface *match_local_interface(struct local_rpc_binding *binding,RPC_IF_HANDLE spec)
{
    if (!rpc_endpoint[0] || !binding || (!binding->mapped && lstrcmpiW(binding->endpoint,rpc_endpoint)))
        return NULL;
    RPC_CLIENT_INTERFACE *client=spec;
    for (struct local_rpc_interface *p=rpc_interfaces;p;p=p->next)
        if ((rpc_listening || (p->flags&RPC_IF_AUTOLISTEN)) && rpc_same_uuid(&p->manager,&uuid_nil) &&
            rpc_same_interface(&p->spec->InterfaceId,&client->InterfaceId))
            return p;
    return NULL;
}

struct local_rpc_call {
    struct local_rpc_call *next;
    DWORD tid;
    RPC_MESSAGE *message;
    struct local_rpc_interface *server;
    BOOL impersonating;
};
static struct local_rpc_call *rpc_calls;

/* A synchronous call stays on the caller's guest thread. Nested calls
 * shadow the previous context and restore it even on a software exception. */
static struct local_rpc_call *current_rpc_call(RPC_BINDING_HANDLE handle)
{
    DWORD tid=GetCurrentThreadId();
    AcquireSRWLockShared(&local_rpc_lock);
    struct local_rpc_call *call=rpc_calls;
    while (call && (call->tid!=tid || (handle && handle!=call->message->Handle))) call=call->next;
    ReleaseSRWLockShared(&local_rpc_lock);
    return call;
}

RPC_STATUS RPC_ENTRY RpcServerInqCallAttributesW(RPC_BINDING_HANDLE binding,void *attributes)
{
    struct local_rpc_call *call=current_rpc_call(binding);
    if (!call) return RPC_S_NO_CALL_ACTIVE;
    RPC_CALL_ATTRIBUTES_V1_W *a=attributes;
    if (!a || (a->Version!=1 && a->Version!=2)) return RPC_S_INVALID_ARG;
    /* There are no remote authenticated principals on the local transport. */
    if (a->Flags&(RPC_QUERY_CLIENT_PRINCIPAL_NAME|RPC_QUERY_SERVER_PRINCIPAL_NAME))
        return RPC_S_BINDING_HAS_NO_AUTH;
    a->AuthenticationLevel=RPC_C_AUTHN_LEVEL_NONE;
    a->AuthenticationService=RPC_C_AUTHN_NONE;
    a->NullSession=FALSE;
    if (a->Version==2) {
        RPC_CALL_ATTRIBUTES_V2_W *v=attributes;
        v->KernelMode=FALSE;
        v->ProtocolSequence=3;
        v->IsClientLocal=rcclLocal;
        v->ClientPID=ULongToHandle(GetCurrentProcessId());
        v->CallStatus=0;
        v->CallType=rctNormal;
        v->OpNum=call->message->ProcNum;
        v->InterfaceUuid=call->server->spec->InterfaceId.SyntaxGUID;
    }
    return RPC_S_OK;
}

RPC_STATUS RPC_ENTRY RpcImpersonateClient(RPC_BINDING_HANDLE binding)
{
    struct local_rpc_call *call=current_rpc_call(binding);
    if (!call) return binding ? RPC_S_WRONG_KIND_OF_BINDING : RPC_S_INVALID_BINDING;
    if (call->impersonating) return RPC_S_OK;
    if (!ImpersonateSelf(SecurityImpersonation)) return GetLastError();
    call->impersonating=TRUE;
    return RPC_S_OK;
}

RPC_STATUS RPC_ENTRY RpcRevertToSelfEx(RPC_BINDING_HANDLE binding)
{
    struct local_rpc_call *call=current_rpc_call(binding);
    if (!call) return binding ? RPC_S_WRONG_KIND_OF_BINDING : RPC_S_INVALID_BINDING;
    if (call->impersonating && !RevertToSelf()) return GetLastError();
    call->impersonating=FALSE;
    return RPC_S_OK;
}

RPC_STATUS RPC_ENTRY I_RpcGetBuffer(RPC_MESSAGE *message)
{
    if (!message || !message->Handle) return RPC_S_INVALID_BINDING;
    if (message->BufferLength>0x4000000) return RPC_S_OUT_OF_MEMORY;
    void *buffer=malloc(message->BufferLength ? message->BufferLength : 1);
    if (!buffer) return RPC_S_OUT_OF_MEMORY;
    message->Buffer=buffer;
    return RPC_S_OK;
}

RPC_STATUS RPC_ENTRY I_RpcFreeBuffer(RPC_MESSAGE *message)
{
    if (!message) return RPC_S_INVALID_ARG;
    free(message->Buffer);
    message->Buffer=NULL;
    message->BufferLength=0;
    return RPC_S_OK;
}

RPC_STATUS RPC_ENTRY I_RpcSendReceive(RPC_MESSAGE *message)
{
    if (!message || !message->RpcInterfaceInformation || (message->BufferLength && !message->Buffer))
        return RPC_S_INVALID_ARG;
    if (message->RpcFlags&RPCFLG_ASYNCHRONOUS) return RPC_S_CANNOT_SUPPORT;
    RPC_CLIENT_INTERFACE *client=message->RpcInterfaceInformation;
    struct local_rpc_call call={NULL,GetCurrentThreadId(),message};
    RPC_STATUS status=RPC_S_OK;
    unsigned proc=message->ProcNum&~RPC_FLAGS_VALID_BIT;
    RPC_DISPATCH_FUNCTION dispatch=NULL;
    AcquireSRWLockExclusive(&local_rpc_lock);
    struct local_rpc_binding *binding=*find_local_rpc_binding(message->Handle);
    status=resolve_rpc_endpoint(binding,client);
    struct local_rpc_interface *entry=status ? NULL : match_local_interface(binding,client);
    if (!status) {
        if (!entry) status=RPC_S_SERVER_UNAVAILABLE;
        else if (entry->flags&RPC_IF_ALLOW_SECURE_ONLY) status=RPC_S_ACCESS_DENIED;
        else if (!rpc_same_interface(&client->TransferSyntax,&entry->spec->TransferSyntax))
            status=RPC_S_UNSUPPORTED_TRANS_SYN;
        else if (entry->limit && entry->active>=entry->limit) status=RPC_S_SERVER_TOO_BUSY;
        else if (!entry->spec->DispatchTable || proc>=entry->spec->DispatchTable->DispatchTableCount ||
                 !(dispatch=entry->spec->DispatchTable->DispatchTable[proc])) status=RPC_S_PROCNUM_OUT_OF_RANGE;
        else {
            entry->active++;
            call.server=entry;
            call.next=rpc_calls;
            rpc_calls=&call;
        }
    }
    ReleaseSRWLockExclusive(&local_rpc_lock);
    if (status) return status;
    RPC_MESSAGE request=*message;
    request.RpcInterfaceInformation=entry->spec;
    request.ManagerEpv=entry->epv;
    request.ProcNum=proc;
    call.message=&request;
    __try {
        if (entry->callback) status=entry->callback(entry->spec,message->Handle);
        if (!status) {
            dispatch(&request);
            if (request.Buffer!=message->Buffer) free(message->Buffer);
            message->Buffer=request.Buffer;
            message->BufferLength=request.BufferLength;
        }
    } __finally {
        if (call.impersonating) RpcRevertToSelfEx(NULL);
        AcquireSRWLockExclusive(&local_rpc_lock);
        struct local_rpc_call **link=&rpc_calls;
        while (*link!=&call) link=&(*link)->next;
        *link=call.next;
        entry->active--;
        WakeAllConditionVariable(&rpc_changed);
        ReleaseSRWLockExclusive(&local_rpc_lock);
    }
    return status;
}

/* This local dispatcher has no pending asynchronous server calls. Reject an
 * unassociated state before inspecting any stub-private fields. */
RPC_STATUS RPC_ENTRY RpcAsyncCompleteCall(PRPC_ASYNC_STATE state,void *reply)
{
    if (!state || state->Size!=sizeof(*state) || !state->RuntimeInfo || !state->StubInfo)
        return RPC_S_INVALID_ASYNC_HANDLE;
    return RPC_S_CANNOT_SUPPORT;
}
