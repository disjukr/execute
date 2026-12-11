static void check_local_rpc_binding(HMODULE rpc)
{
    RPC_STATUS (WINAPI *create)(RPC_BINDING_HANDLE_TEMPLATE *,RPC_BINDING_HANDLE_SECURITY *,
                                RPC_BINDING_HANDLE_OPTIONS *,RPC_BINDING_HANDLE *)=
        (void *)GetProcAddress(rpc,"RpcBindingCreateW");
    RPC_STATUS (WINAPI *bind)(void *,RPC_BINDING_HANDLE,RPC_IF_HANDLE)=
        (void *)GetProcAddress(rpc,"RpcBindingBind");
    RPC_STATUS (WINAPI *release)(RPC_BINDING_HANDLE *)=(void *)GetProcAddress(rpc,"RpcBindingFree");
    if (!create || !bind || !release) ExitProcess(563);

    WCHAR endpoint[]=L"Execute.RPC.NoSuchEndpoint";
    RPC_BINDING_HANDLE_TEMPLATE template={.Version=1,.ProtocolSequence=3,.StringEndpoint=endpoint};
    RPC_BINDING_HANDLE_SECURITY security={.Version=1,.AuthnLevel=RPC_C_AUTHN_LEVEL_PKT_PRIVACY,
                                          .AuthnSvc=RPC_C_AUTHN_WINNT};
    RPC_BINDING_HANDLE first=NULL,other=NULL;
    if (create(&template,&security,NULL,&first) || !first ||
        create(&template,NULL,NULL,&other) || !other || first==other)
        ExitProcess(564);

    RPC_CLIENT_INTERFACE spec={.Length=sizeof(spec)};
    spec.InterfaceId.SyntaxGUID.Data1=0xad8c2741;
    spec.InterfaceId.SyntaxVersion.MajorVersion=1;
    spec.TransferSyntax.SyntaxGUID=(GUID){0x8a885d04,0x1ceb,0x11c9,{0x9f,0xe8,8,0,0x2b,0x10,0x48,0x60}};
    spec.TransferSyntax.SyntaxVersion.MajorVersion=2;
    if (bind(NULL,first,&spec)!=RPC_S_SERVER_UNAVAILABLE ||
        bind(NULL,other,&spec)!=RPC_S_SERVER_UNAVAILABLE ||
        release(&first) || first || release(&other) || other ||
        release(&first)!=RPC_S_INVALID_BINDING)
        ExitProcess(565);

    template.ProtocolSequence=1;
    if (create(&template,NULL,NULL,&first)!=RPC_S_CANNOT_SUPPORT || first) ExitProcess(566);
    template.Version=0;
    if (create(&template,NULL,NULL,&first)!=RPC_S_INVALID_ARG || first) ExitProcess(567);
}
