static void check_ndr_transport_error(HMODULE rpc,RPC_BINDING_HANDLE binding,RPC_CLIENT_INTERFACE *spec)
{
    CLIENT_CALL_RETURN (__cdecl *call)(MIDL_STUBLESS_PROXY_INFO *,ULONG,void *,...)=
        (void *)GetProcAddress(rpc,"NdrClientCall3");
    const unsigned short offsets[]={0};
    unsigned char format[]={0x32,0,0,0,8,0,0,0};
    MIDL_SYNTAX_INFO syntax={.TransferSyntax={{0x8a885d04,0x1ceb,0x11c9,
        {0x9f,0xe8,0x08,0x00,0x2b,0x10,0x48,0x60}},{2,0}},
        .ProcString=format,.FmtStringOffset=offsets};
    MIDL_STUB_DESC stub={.RpcInterfaceInformation=spec,.IMPLICIT_HANDLE_INFO.pPrimitiveHandle=&binding};
    MIDL_STUBLESS_PROXY_INFO info={.pStubDesc=&stub,.nCount=1,.pSyntaxInfo=&syntax};
    DWORD caught=0;
    if (!call) ExitProcess(2239);
    __try {
        call(&info,0,NULL);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        caught=GetExceptionCode();
    }
    if (caught!=RPC_S_SERVER_UNAVAILABLE) ExitProcess(2240);
}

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
    check_ndr_transport_error(rpc,first,&spec);
    if (bind(NULL,first,&spec)!=RPC_S_SERVER_UNAVAILABLE ||
        bind(NULL,other,&spec)!=RPC_S_SERVER_UNAVAILABLE ||
        release(&first) || first || release(&other) || other ||
        release(&first)!=RPC_S_INVALID_BINDING)
        ExitProcess(565);

    RPC_STATUS (WINAPI *compose)(RPC_WSTR,RPC_WSTR,RPC_WSTR,RPC_WSTR,RPC_WSTR,RPC_WSTR *)=
        (void *)GetProcAddress(rpc,"RpcStringBindingComposeW");
    RPC_STATUS (WINAPI *parse)(RPC_WSTR,RPC_WSTR *,RPC_WSTR *,RPC_WSTR *,RPC_WSTR *,RPC_WSTR *)=
        (void *)GetProcAddress(rpc,"RpcStringBindingParseW");
    RPC_STATUS (WINAPI *from)(RPC_WSTR,RPC_BINDING_HANDLE *)=(void *)GetProcAddress(rpc,"RpcBindingFromStringBindingW");
    RPC_STATUS (WINAPI *resolve)(RPC_BINDING_HANDLE,RPC_IF_HANDLE)=(void *)GetProcAddress(rpc,"RpcEpResolveBinding");
    RPC_STATUS (WINAPI *auth)(RPC_BINDING_HANDLE,RPC_WSTR,ULONG,ULONG,void *,ULONG,RPC_SECURITY_QOS *)=
        (void *)GetProcAddress(rpc,"RpcBindingSetAuthInfoExW");
    RPC_STATUS (WINAPI *dispose)(RPC_WSTR *)=(void *)GetProcAddress(rpc,"RpcStringFreeW");
    RPC_WSTR binding=NULL,parsed=NULL;
    if (!compose || !parse || !from || !resolve || !auth || !dispose ||
        compose(NULL,L"ncalrpc",NULL,L"Port[1]:A",NULL,&binding) ||
        parse(binding,NULL,NULL,NULL,&parsed,NULL) || !parsed || lstrcmpW(parsed,L"Port[1]:A") ||
        dispose(&parsed) || from(binding,&first) || !first || dispose(&binding) ||
        auth(first,NULL,RPC_C_AUTHN_LEVEL_PKT_PRIVACY,RPC_C_AUTHN_WINNT,NULL,RPC_C_AUTHZ_NONE,NULL) ||
        resolve(first,&spec) || bind(NULL,first,&spec)!=RPC_S_SERVER_UNAVAILABLE ||
        release(&first) || first) ExitProcess(2237);
    if (from(L"ncalrpc:",&first) || resolve(first,&spec)!=EPT_S_NOT_REGISTERED ||
        release(&first) || from(L"ncalrpc:[one,two]",&first)!=RPC_S_INVALID_STRING_BINDING || first ||
        from(L"invalid@ncalrpc:[port]",&first)!=RPC_S_INVALID_STRING_UUID || first) ExitProcess(2238);

    template.ProtocolSequence=1;
    if (create(&template,NULL,NULL,&first)!=RPC_S_CANNOT_SUPPORT || first) ExitProcess(566);
    template.Version=0;
    if (create(&template,NULL,NULL,&first)!=RPC_S_INVALID_ARG || first) ExitProcess(567);
}
