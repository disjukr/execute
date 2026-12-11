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
    if (associate(packet,port,event,1,2,0,3,NULL) || !CloseHandle(packet) ||
        !SetEvent(event) || remove(port,&record,1,&count,&timeout,FALSE)!=0x102 ||
        !CloseHandle(event)) ExitProcess(151);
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
    HANDLE thread=CreateThread(NULL,0,deliver_completion,port,0,NULL);
    timeout.QuadPart=-30000000;
    if (!thread || remove(port,records,3,&removed,&timeout,TRUE) || removed!=1 ||
        records[0].key!=0x9876543210123456ull || records[0].value!=7 || records[0].information!=15 ||
        WaitForSingleObject(thread,3000)!=WAIT_OBJECT_0 || !CloseHandle(thread) ||
        !CloseHandle(reserve)) ExitProcess(145);
    check_wait_packet(ntdll,port,remove);
    if (!CloseHandle(port)) ExitProcess(145);
}
