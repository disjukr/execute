/* Scalar Oi2 requests on the local NDR32 transport. Do not invoke a manager
 * for a signature whose layout or lifetime the dispatcher cannot reproduce. */
static const MIDL_SERVER_INFO *local_server_info(PRPC_MESSAGE message)
{
    if (!message || !message->RpcInterfaceInformation) RpcRaiseException(RPC_X_BAD_STUB_DATA);
    RPC_SERVER_INTERFACE *server=message->RpcInterfaceInformation;
    if (!server->DispatchTable || message->ProcNum>=server->DispatchTable->DispatchTableCount)
        RpcRaiseException(RPC_S_PROCNUM_OUT_OF_RANGE);
    const MIDL_SERVER_INFO *info=server->InterpreterInfo;
    if (!info || !info->DispatchTable || !info->ProcString || !info->FmtStringOffset)
        RpcRaiseException(RPC_X_BAD_STUB_DATA);
    return info;
}

static unsigned ndr_integer_size(unsigned code)
{
    switch (code) {
    case 1: case 2: case 3: case 4: return 1;
    case 5: case 6: case 7: return 2;
    case 8: case 9: case 14: case 16: return 4;
    case 11: return 8;
    default: RpcRaiseException(RPC_S_CANNOT_SUPPORT);
    }
}

void RPC_ENTRY NdrServerCall2(PRPC_MESSAGE message)
{
    const MIDL_SERVER_INFO *info=local_server_info(message);
    const unsigned char *proc=info->ProcString+info->FmtStringOffset[message->ProcNum];
    const unsigned char *header=proc+((proc[1]&8) ? 10 : 6);
    ULONG_PTR args[4]={0};
    if (!proc[0]) {
        if (header[0]!=0x32 || header[1] || header[2] || header[3]) RpcRaiseException(RPC_S_CANNOT_SUPPORT);
        args[0]=(ULONG_PTR)message->Handle;
        header+=4;
    } else if (proc[0]!=0x32 && proc[0]!=0x33) RpcRaiseException(RPC_S_CANNOT_SUPPORT);
    if ((proc[1]&4) || !(proc[1]&0x40) || (header[4]&0x20) ||
        (message->DataRepresentation&0xffff)!=NDR_LOCAL_DATA_REPRESENTATION ||
        (info->ThunkTable && info->ThunkTable[message->ProcNum])) RpcRaiseException(RPC_S_CANNOT_SUPPORT);
    const unsigned char *param=header+6;
    if (header[4]&0x40) param+=*param;
    const BYTE *data=message->Buffer;
    unsigned offset=0,returned=0;
    for (unsigned i=0;i<header[5];++i,param+=6) {
        unsigned flags=param[0]+(param[1]<<8),stack=param[2]+(param[3]<<8);
        if (!(flags&0x40) || (flags&0x100)) RpcRaiseException(RPC_S_CANNOT_SUPPORT);
        unsigned size=ndr_integer_size(param[4]);
        if (flags&0x20) { returned=size; continue; }
        if (!(flags&8) || (flags&16) || stack%8 || stack>=sizeof(args)) RpcRaiseException(RPC_S_CANNOT_SUPPORT);
        offset=(offset+size-1)&~(size-1);
        if (!data || offset+size>message->BufferLength) RpcRaiseException(RPC_X_BAD_STUB_DATA);
        for (unsigned j=0;j<size;++j) args[stack/8]|=(ULONG_PTR)data[offset++]<<(j*8);
    }
    typedef ULONG_PTR (RPC_ENTRY *manager_fn)(ULONG_PTR,ULONG_PTR,ULONG_PTR,ULONG_PTR);
    manager_fn fn=(manager_fn)info->DispatchTable[message->ProcNum];
    if (!fn) RpcRaiseException(RPC_S_PROCNUM_OUT_OF_RANGE);
    ULONG_PTR result=fn(args[0],args[1],args[2],args[3]);
    message->BufferLength=returned;
    RPC_STATUS status=I_RpcGetBuffer(message);
    if (status) RpcRaiseException(status);
    for (unsigned j=0;j<returned;++j) ((BYTE *)message->Buffer)[j]=result>>(j*8);
}

void RPC_ENTRY NdrServerCallAll(PRPC_MESSAGE message)
{
    if (message && message->TransferSyntax && !rpc_same_interface(message->TransferSyntax,&ndr_syntax_id))
        RpcRaiseException(RPC_S_UNSUPPORTED_TRANS_SYN);
    NdrServerCall2(message);
}

void RPC_ENTRY NdrAsyncServerCall(PRPC_MESSAGE message)
{
    local_server_info(message);
    /* No async RPC state has been allocated on this synchronous transport. */
    RpcRaiseException(RPC_S_INVALID_ASYNC_HANDLE);
}

void RPC_ENTRY Ndr64AsyncServerCallAll(PRPC_MESSAGE message)
{
    if (message && message->TransferSyntax && !rpc_same_interface(message->TransferSyntax,&ndr_syntax_id))
        RpcRaiseException(RPC_S_UNSUPPORTED_TRANS_SYN);
    NdrAsyncServerCall(message);
}
