struct completion_record {
    ULONG_PTR key,value;
    LONG status;
    ULONG padding;
    ULONG_PTR information;
};

static LONG (WINAPI *post_completion)(HANDLE,ULONG_PTR,ULONG_PTR,LONG,ULONG_PTR);

static DWORD WINAPI deliver_completion(void *port)
{
    Sleep(40);
    return post_completion(port,0x9876543210123456ull,7,0,15) ? 1 : 0;
}

static const WCHAR wait_packet_listener_name[]=L"\\BaseNamedObjects\\ExecuteWaitPacketListener";

struct wait_packet_port_name { USHORT length,capacity; const WCHAR *text; };
struct wait_packet_message {
    USHORT data_length,total_length,type,data_offset;
    ULONG_PTR process,thread;
    ULONG id,padding;
    ULONG_PTR view;
};

static DWORD WINAPI connect_wait_packet_listener(void *unused)
{
    struct wait_packet_port_name name={
        sizeof(wait_packet_listener_name)-sizeof(WCHAR),sizeof(wait_packet_listener_name),wait_packet_listener_name
    };
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *connect)(HANDLE *,void *,void *,void *,DWORD,void *,void *,SIZE_T *,void *,void *,LARGE_INTEGER *)=
        (void *)GetProcAddress(ntdll,"NtAlpcConnectPort");
    struct wait_packet_message request={.total_length=sizeof(request)};
    SIZE_T size=sizeof(request);
    LARGE_INTEGER timeout={.QuadPart=-30000000};
    HANDLE port=NULL;
    /* The listener refuses the request after proving its delivery. */
    return !connect || connect(&port,&name,NULL,NULL,0,NULL,&request,&size,NULL,NULL,&timeout)!=(LONG)0xc0000041;
}

static void check_alpc_wait_packet(HMODULE ntdll,HANDLE port,HANDLE packet,
    LONG (WINAPI *associate)(HANDLE,HANDLE,HANDLE,ULONG_PTR,ULONG_PTR,LONG,ULONG_PTR,BOOLEAN *),
    LONG (WINAPI *take)(HANDLE,struct completion_record *,ULONG,ULONG *,LARGE_INTEGER *,BOOLEAN))
{
    LONG (WINAPI *create)(HANDLE *,void *,void *)=(void *)GetProcAddress(ntdll,"NtAlpcCreatePort");
    LONG (WINAPI *exchange)(HANDLE,DWORD,void *,void *,void *,SIZE_T *,void *,LARGE_INTEGER *)=
        (void *)GetProcAddress(ntdll,"NtAlpcSendWaitReceivePort");
    LONG (WINAPI *accept)(HANDLE *,HANDLE,DWORD,void *,void *,ULONG_PTR,void *,void *,BOOLEAN)=
        (void *)GetProcAddress(ntdll,"NtAlpcAcceptConnectPort");
    struct wait_packet_port_name name={
        sizeof(wait_packet_listener_name)-sizeof(WCHAR),sizeof(wait_packet_listener_name),wait_packet_listener_name
    };
    struct { ULONG size; HANDLE root; const void *name; ULONG flags; void *security,*qos; } attrs={
        sizeof(attrs),NULL,&name,0x40,NULL,NULL
    };
    struct { ULONG flags; SECURITY_QUALITY_OF_SERVICE qos; SIZE_T maximum,reserved[6]; } settings={
        0x70000,{sizeof(SECURITY_QUALITY_OF_SERVICE),SecurityIdentification},sizeof(struct wait_packet_message)
    };
    HANDLE listener=NULL;
    BOOLEAN signaled=TRUE;
    if (!create || !exchange || !accept || create(&listener,&attrs,&settings) || !listener ||
        associate(packet,port,listener,0x1234567800000042ull,7,0,0,&signaled) || signaled)
        ExitProcess(527);
    HANDLE thread=CreateThread(NULL,0,connect_wait_packet_listener,NULL,0,NULL);
    LARGE_INTEGER timeout={.QuadPart=-30000000};
    struct completion_record completed;
    ULONG count=0;
    if (!thread || take(port,&completed,1,&count,&timeout,FALSE) || count!=1 ||
        completed.key!=0x1234567800000042ull || completed.value!=7 || completed.status || completed.information ||
        WaitForSingleObject(listener,0)!=WAIT_OBJECT_0)
        ExitProcess(528);
    struct wait_packet_message request;
    SIZE_T size=sizeof(request);
    HANDLE ignored=NULL;
    DWORD exit=1;
    if (exchange(listener,0,NULL,NULL,&request,&size,NULL,&timeout) || size!=sizeof(request) ||
        request.type!=10 || !request.id || WaitForSingleObject(listener,0)!=WAIT_TIMEOUT ||
        accept(&ignored,listener,0,NULL,NULL,0,&request,NULL,FALSE) || ignored ||
        WaitForSingleObject(thread,3000)!=WAIT_OBJECT_0 || !GetExitCodeThread(thread,&exit) || exit ||
        !CloseHandle(thread) || !CloseHandle(listener))
        ExitProcess(529);
}

static void check_timer_wait_packet(HANDLE port,HANDLE packet,
    LONG (WINAPI *associate)(HANDLE,HANDLE,HANDLE,ULONG_PTR,ULONG_PTR,LONG,ULONG_PTR,BOOLEAN *),
    LONG (WINAPI *cancel)(HANDLE,BOOLEAN),
    LONG (WINAPI *remove)(HANDLE,struct completion_record *,ULONG,ULONG *,LARGE_INTEGER *,BOOLEAN))
{
    HANDLE timer=CreateWaitableTimerW(NULL,FALSE,NULL);
    BOOLEAN signaled=TRUE;
    LARGE_INTEGER due={.QuadPart=-200000}, timeout={.QuadPart=-30000000}, poll={.QuadPart=0};
    struct completion_record record={0};
    ULONG count=0;
    if (!timer || associate(packet,port,timer,1,2,0,3,&signaled) || signaled ||
        cancel(packet,FALSE) || !SetWaitableTimer(timer,&due,0,NULL,NULL,FALSE) ||
        WaitForSingleObject(timer,3000)!=WAIT_OBJECT_0 ||
        remove(port,&record,1,&count,&poll,FALSE)!=0x102 || count)
        ExitProcess(530);
    signaled=TRUE;
    if (associate(packet,port,timer,0x1234567800000053ull,17,(LONG)0xc000000d,19,&signaled) ||
        signaled || !SetWaitableTimer(timer,&due,0,NULL,NULL,FALSE) ||
        remove(port,&record,1,&count,&timeout,FALSE) || count!=1 ||
        record.key!=0x1234567800000053ull || record.value!=17 ||
        record.status!=(LONG)0xc000000d || record.information!=19 ||
        WaitForSingleObject(timer,0)!=WAIT_TIMEOUT || cancel(packet,FALSE)!=(LONG)0xc0000120)
        ExitProcess(531);
    if (associate(packet,port,timer,1,2,0,3,NULL) || !CloseHandle(packet) ||
        !SetWaitableTimer(timer,&due,0,NULL,NULL,FALSE) ||
        WaitForSingleObject(timer,3000)!=WAIT_OBJECT_0 ||
        remove(port,&record,1,&count,&poll,FALSE)!=0x102 || count || !CloseHandle(timer))
        ExitProcess(532);
}

static void check_wait_packet(HMODULE ntdll,HANDLE port,
    LONG (WINAPI *remove)(HANDLE,struct completion_record *,ULONG,ULONG *,LARGE_INTEGER *,BOOLEAN))
{
    LONG (WINAPI *create)(HANDLE *,DWORD,void *)=(void *)GetProcAddress(ntdll,"NtCreateWaitCompletionPacket");
    LONG (WINAPI *associate)(HANDLE,HANDLE,HANDLE,ULONG_PTR,ULONG_PTR,LONG,ULONG_PTR,BOOLEAN *)=
        (void *)GetProcAddress(ntdll,"NtAssociateWaitCompletionPacket");
    LONG (WINAPI *cancel)(HANDLE,BOOLEAN)=(void *)GetProcAddress(ntdll,"NtCancelWaitCompletionPacket");
    HANDLE event=CreateEventW(NULL,FALSE,FALSE,NULL), packet=NULL;
    if (!create || !associate || !cancel || !event || create(&packet,GENERIC_ALL,NULL) ||
        cancel(packet,TRUE)!=(LONG)0xc0000120) ExitProcess(146);
    BOOLEAN signaled=TRUE;
    if (associate(packet,port,event,1,2,0,3,&signaled) || signaled ||
        associate(packet,port,event,1,2,0,3,NULL)!=(LONG)0xc00000ef ||
        cancel(packet,FALSE) || cancel(packet,TRUE)!=(LONG)0xc0000120) ExitProcess(147);
    if (!SetEvent(event) || associate(packet,port,event,1,2,0,3,&signaled) || !signaled ||
        WaitForSingleObject(event,0)!=WAIT_TIMEOUT ||
        cancel(packet,FALSE)!=0x103 || cancel(packet,TRUE)) ExitProcess(148);
    struct completion_record record={0};
    LARGE_INTEGER timeout={.QuadPart=0};
    ULONG count=0;
    if (remove(port,&record,1,&count,&timeout,FALSE)!=0x102 || count) ExitProcess(149);
    if (associate(packet,port,event,0xabcdef0000000042ull,17,(LONG)0xc000000d,19,NULL) ||
        !SetEvent(event) || remove(port,&record,1,&count,&timeout,FALSE) || count!=1 ||
        record.key!=0xabcdef0000000042ull || record.value!=17 || record.status!=(LONG)0xc000000d ||
        record.information!=19 || cancel(packet,FALSE)!=(LONG)0xc0000120) ExitProcess(150);
    check_alpc_wait_packet(ntdll,port,packet,associate,remove);
    if (associate(packet,port,event,1,2,0,3,NULL) || !CloseHandle(packet) ||
        !SetEvent(event) || remove(port,&record,1,&count,&timeout,FALSE)!=0x102 ||
        !CloseHandle(event)) ExitProcess(151);
    packet=NULL;
    if (create(&packet,GENERIC_ALL,NULL) || !packet) ExitProcess(530);
    check_timer_wait_packet(port,packet,associate,cancel,remove);
}

static void check_io_completion(void)
{
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *create)(HANDLE *,DWORD,void *,ULONG)=(void *)GetProcAddress(ntdll,"NtCreateIoCompletion");
    LONG (WINAPI *reserve_object)(HANDLE *,void *,ULONG)=(void *)GetProcAddress(ntdll,"NtAllocateReserveObject");
    LONG (WINAPI *post_ex)(HANDLE,HANDLE,ULONG_PTR,ULONG_PTR,LONG,ULONG_PTR)=
        (void *)GetProcAddress(ntdll,"NtSetIoCompletionEx");
    LONG (WINAPI *remove)(HANDLE,struct completion_record *,ULONG,ULONG *,LARGE_INTEGER *,BOOLEAN)=
        (void *)GetProcAddress(ntdll,"NtRemoveIoCompletionEx");
    post_completion=(void *)GetProcAddress(ntdll,"NtSetIoCompletion");
    HANDLE port=NULL,reserve=NULL;
    if (!create || !reserve_object || !post_ex || !remove || !post_completion ||
        create(&port,0x001f0003,NULL,1) || !port || reserve_object(&reserve,NULL,1) || !reserve) ExitProcess(141);
    struct completion_record records[3]={0};
    LARGE_INTEGER timeout={.QuadPart=0};
    ULONG removed=17;
    if (remove(port,records,3,&removed,&timeout,FALSE)!=0x102 || removed) ExitProcess(142);
    if (post_ex(port,NULL,1,2,0,3)!=(LONG)0xc0000008 ||
        post_ex(port,reserve,0x1122334455667788ull,0x8877665544332211ull,(LONG)0xc0000022,
                0x1234000011112222ull) ||
        post_completion(port,4,5,0,6)) ExitProcess(143);
    if (remove(port,records,3,&removed,&timeout,FALSE) || removed!=2 ||
        records[0].key!=0x1122334455667788ull || records[0].value!=0x8877665544332211ull ||
        records[0].status!=(LONG)0xc0000022 || records[0].information!=0x1234000011112222ull ||
        records[1].key!=4 || records[1].value!=5 || records[1].status || records[1].information!=6)
        ExitProcess(144);
    static struct completion_record batch[131];
    for (ULONG i=0;i<130;i++)
        if (post_completion(port,i,i+1,0,i+2)) ExitProcess(146);
    if (remove(port,batch,131,&removed,&timeout,FALSE) || removed!=130) ExitProcess(147);
    for (ULONG i=0;i<removed;i++)
        if (batch[i].key!=i || batch[i].value!=i+1 || batch[i].information!=i+2) ExitProcess(148);
    HANDLE thread=CreateThread(NULL,0,deliver_completion,port,0,NULL);
    timeout.QuadPart=-30000000;
    if (!thread || remove(port,records,3,&removed,&timeout,TRUE) || removed!=1 ||
        records[0].key!=0x9876543210123456ull || records[0].value!=7 || records[0].information!=15 ||
        WaitForSingleObject(thread,3000)!=WAIT_OBJECT_0 || !CloseHandle(thread) ||
        !CloseHandle(reserve)) ExitProcess(145);
    check_wait_packet(ntdll,port,remove);
    if (!CloseHandle(port)) ExitProcess(145);
}
