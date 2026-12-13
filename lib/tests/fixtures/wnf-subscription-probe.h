typedef LONG (NTAPI *wnf_probe_callback)(UINT64,ULONG,const GUID *,void *,const void *,ULONG);
typedef LONG (NTAPI *wnf_probe_subscribe)(void **,UINT64,ULONG,wnf_probe_callback,void *,const GUID *,ULONG,ULONG);
typedef LONG (NTAPI *wnf_probe_unsubscribe)(void *);

static LONG NTAPI unexpected_wnf_callback(UINT64 state,ULONG stamp,const GUID *type,
                                         void *context,const void *data,ULONG size)
{
    (void)state;
    (void)stamp;
    (void)type;
    (void)context;
    (void)data;
    (void)size;
    ExitProcess(2110);
}

static void check_wnf_subscriptions(void)
{
    const UINT64 dx=0x41c61629a3bd0075ull,energy=0x41c6013da3bc2075ull,uncatalogued=0x41c6013da3bc2875ull;
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    const UINT64 removal=0x41c61629a3bc60b5ull;
    LONG (NTAPI *query)(const UINT64 *,const GUID *,const void *,ULONG *,void *,ULONG *)=
        (void *)required(ntdll,"NtQueryWnfStateData");
    wnf_probe_subscribe subscribe=(void *)required(ntdll,"RtlSubscribeWnfStateChangeNotification");
    wnf_probe_unsubscribe unsubscribe=(void *)required(ntdll,"RtlUnsubscribeWnfStateChangeNotification");
    wnf_probe_unsubscribe unsubscribe_wait=(void *)required(ntdll,"RtlUnsubscribeWnfNotificationWaitForCompletion");
    LONG (NTAPI *publish)(UINT64,const GUID *,const void *,ULONG,const void *)=
        (void *)required(ntdll,"RtlPublishWnfStateData");
    BOOLEAN (NTAPI *is_multi_session)(void)=(void *)required(ntdll,"RtlIsMultiSessionSku");
    if (is_multi_session()) ExitProcess(2116);
    DWORD sample=42;
    if (publish(dx,NULL,&sample,sizeof(sample),NULL)!=(LONG)0xc0000022 ||
        publish(uncatalogued,NULL,&sample,sizeof(sample),NULL)!=(LONG)0xc00000bb ||
        publish(dx,NULL,NULL,sizeof(sample),NULL)!=(LONG)0xc0000005 ||
        publish(0,NULL,NULL,0,NULL)!=(LONG)0xc000000d)
        ExitProcess(2115);
    void *first=NULL,*second=NULL,*fresh=NULL,*bad=(void *)1;
    ULONG stamp=MAXDWORD, size=0;
    void *registration=NULL;
    if (query(&removal,NULL,NULL,&stamp,NULL,&size) || stamp || size ||
        subscribe(&registration,removal,stamp,unexpected_wnf_callback,NULL,NULL,0,0) ||
        !registration || unsubscribe(registration))
        ExitProcess(2117);
    static const UINT64 adapters[]={0x41c61629a3bc8075ull,0x41c61629a3bc8875ull,0x41c61629a3bcb835ull,
                                   0x41c61629a3bcc035ull,0x41c61629a3bc5835ull,
                                   0x41c61629a3bc1035ull,0x41c61629a3bc9035ull,0x41c61629a3bc7075ull,
                                   0x41c61629a3bca075ull,0x41c61629a3bcd075ull};
    void *changes[ARRAYSIZE(adapters)];
    for (unsigned i=0;i<ARRAYSIZE(adapters);++i) {
        changes[i]=NULL;
        stamp=MAXDWORD;
        size=0;
        if (query(&adapters[i],NULL,NULL,&stamp,NULL,&size) || stamp || size ||
            subscribe(&changes[i],adapters[i],stamp,unexpected_wnf_callback,NULL,NULL,0,0) ||
            !changes[i]) ExitProcess(2118);
    }
    for (unsigned i=0;i<ARRAYSIZE(adapters);++i)
        if (unsubscribe_wait(changes[i])) ExitProcess(2119);
    if (subscribe(&first,dx,0,unexpected_wnf_callback,(void *)1,NULL,0,0) || !first ||
        subscribe(&second,dx,0,unexpected_wnf_callback,(void *)1,NULL,0,0) || !second || first==second)
        ExitProcess(2111);
    if (subscribe(&bad,energy,0,unexpected_wnf_callback,NULL,NULL,0,0)!=(LONG)0xc00000bb || bad ||
        subscribe(&bad,uncatalogued,0,unexpected_wnf_callback,NULL,NULL,0,0)!=(LONG)0xc00000bb || bad ||
        subscribe(&bad,dx,0,(wnf_probe_callback)1,NULL,NULL,0,0)!=(LONG)0xc0000005 || bad ||
        subscribe((void **)1,dx,0,unexpected_wnf_callback,NULL,NULL,0,0)!=(LONG)0xc0000005)
        ExitProcess(2112);
    if (unsubscribe(first) || unsubscribe(first)!=(LONG)0xc0000008 ||
        subscribe(&fresh,energy,1,unexpected_wnf_callback,NULL,NULL,0,0) ||
        !fresh || fresh==first || fresh==second)
        ExitProcess(2113);
    if (unsubscribe((void *)1)!=(LONG)0xc0000008 ||
        unsubscribe_wait(fresh) || unsubscribe_wait(second) || unsubscribe(second)!=(LONG)0xc0000008)
        ExitProcess(2114);
}
