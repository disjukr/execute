/* NDR32 syntax selection is Wine's. The guest transport currently has a
 * local endpoint mapper only. Resolve the binding before interpreting any
 * application buffers, and propagate transport errors as RPC exceptions. */
#define ERR(...) ((void)0)
#define FIXME(...) ((void)0)
#include "wine-rpc-raise.inc"

static LONG_PTR bind_ndr_client(const MIDL_STUB_DESC *stub,const unsigned char *format,
                                 void **args,BOOL object)
{
    enum { explicit_handle=0, primitive=0x32, automatic=0x33, rpc_flags=8, by_pointer=128 };
    if (!stub || !format || !stub->RpcInterfaceInformation) RpcRaiseException(RPC_X_BAD_STUB_DATA);
    RPC_BINDING_HANDLE binding=NULL;
    switch (format[0]) {
    case explicit_handle: {
        const unsigned char *desc=format+((format[1]&rpc_flags) ? 10 : 6);
        if (desc[0]!=primitive) RpcRaiseException(RPC_S_CANNOT_SUPPORT);
        unsigned offset=desc[2]|(desc[3]<<8),size=desc[-2]|(desc[-1]<<8);
        if (offset%sizeof(void *) || offset+sizeof(void *)>size) RpcRaiseException(RPC_X_BAD_STUB_DATA);
        binding=args[offset/sizeof(void *)];
        if (desc[1]&by_pointer) {
            if (!binding) RpcRaiseException(RPC_X_NULL_REF_POINTER);
            binding=*(RPC_BINDING_HANDLE *)binding;
        }
        break;
    }
    case automatic:
        if (stub->IMPLICIT_HANDLE_INFO.pAutoHandle) binding=*stub->IMPLICIT_HANDLE_INFO.pAutoHandle;
        if (!binding) RpcRaiseException(EPT_S_NOT_REGISTERED);
        break;
    case primitive:
        if (stub->IMPLICIT_HANDLE_INFO.pPrimitiveHandle) binding=*stub->IMPLICIT_HANDLE_INFO.pPrimitiveHandle;
        break;
    default:
        RpcRaiseException(RPC_S_CANNOT_SUPPORT);
    }
    if (!binding) RpcRaiseException(RPC_S_INVALID_BINDING);
    RPC_STATUS status=RpcEpResolveBinding(binding,stub->RpcInterfaceInformation);
    if (!status) status=RpcBindingBind(NULL,binding,stub->RpcInterfaceInformation);
    RpcRaiseException(status ? status : RPC_S_CANNOT_SUPPORT);
}

static int compare_syntax(const void *a,const void *b,SIZE_T n)
{
    const BYTE *left=a,*right=b;
    while (n--) if (*left++!=*right++) return 1;
    return 0;
}

#include "wine-rpc-ndr-client.inc"

CLIENT_CALL_RETURN RPC_VAR_ENTRY NdrClientCall3(MIDL_STUBLESS_PROXY_INFO *info,ULONG proc,void *result,...)
{
    if (!info || !info->pStubDesc || !info->pSyntaxInfo) RpcRaiseException(RPC_X_BAD_STUB_DATA);
    va_list args;
    va_start(args,result);
    CLIENT_CALL_RETURN ret;
    ret.Simple=ndr64_client_call(info,proc,result,(void **)args);
    va_end(args);
    return ret;
}
