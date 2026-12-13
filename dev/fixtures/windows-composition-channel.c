#include <windows.h>

void start(void)
{
    HMODULE u=LoadLibraryW(L"win32u.dll");
    LONG (WINAPI *create)(UINT *,UINT *,UINT **)=(void *)GetProcAddress(u,"NtDCompositionCreateChannel");
    LONG (WINAPI *destroy)(UINT)=(void *)GetProcAddress(u,"NtDCompositionDestroyChannel");
    LONG (WINAPI *batch)(UINT,UINT,UINT *,BYTE *)=(void *)GetProcAddress(u,"NtDCompositionProcessChannelBatchBuffer");
    LONG (WINAPI *section)(UINT,UINT,UINT64,HANDLE *)=(void *)GetProcAddress(u,"NtDCompositionCreateAndBindSharedSection");
    LONG (WINAPI *set_event)(UINT,HANDLE)=(void *)GetProcAddress(u,"NtDCompositionSetChannelCommitCompletionEvent");
    LONG (WINAPI *commit)(UINT,UINT *,BYTE *,UINT,UINT)=(void *)GetProcAddress(u,"NtDCompositionCommitChannel");
    LONG (WINAPI *sync)(UINT)=(void *)GetProcAddress(u,"NtDCompositionSynchronize");
    LONG (WINAPI *app_id)(UINT,UINT64,const WCHAR *)=(void *)GetProcAddress(u,"NtDCompositionTelemetrySetApplicationId");
    LONG (WINAPI *create_shared)(UINT,HANDLE *)=(void *)GetProcAddress(u,"NtDCompositionCreateSharedResourceHandle");
    LONG (WINAPI *frame)(UINT,UINT64 *)=(void *)GetProcAddress(u,"NtDCompositionGetFrameId");
    LONG (WINAPI *batch_frame)(UINT,UINT,UINT64 *)=(void *)GetProcAddress(u,"NtDCompositionGetFrameIdFromBatchId");
    if (!create_shared || !frame || !batch_frame) ExitProcess(25);
    if (!app_id || !sync || !commit || !set_event || !create || !destroy || !batch || !section) ExitProcess(1);
    UINT channel=0,size=4096,*buffer=NULL,count=99;
    BYTE retry=1;
    if (create(&channel,&size,&buffer) || !channel || !buffer || size<32) ExitProcess(2);
    if (app_id(channel,4,L"Test") || app_id(channel,0,NULL) || !app_id(channel,1,NULL) ||
        !app_id(channel,151,L"Test") || !app_id(0,0,NULL)) ExitProcess(24);
    count=1; retry=1;
    if (batch(channel,0,&count,&retry) || count || retry) ExitProcess(31);
    buffer[0]=2; buffer[1]=1; buffer[2]=0x9b; buffer[3]=0;
    buffer[4]=2; buffer[5]=1; buffer[6]=0x9b; buffer[7]=0;
    HANDLE handle=NULL;
    if (!batch(channel,32,&count,&retry) || !batch(channel,12,&count,&retry) ||
        !section(channel,1,4096,&handle) || handle) ExitProcess(3);
    /* One complete batch, then reuse the same buffer from byte zero. */
    static const UINT commands[]={
        2,1,0x9b,0,
        2,200,0x16,0,
        0xf,200,0,16,0,0,0,0x3f800000,
        2,3,0xb4,0,
        0x10,3,4,200,
        0xb,3,0,0,0x20000000,0,
        0xc,3,1,0,
        0xb,3,38,1,0x928,0,
        0x10,3,0x80000001,200,
        0xf,3,29,8,0,0,
        0xf,3,29,0,
        0x11,3,13,1,200,
        2,4,9,0,
        2,5,9,0,
        2,6,9,0,
        0x14,4,5,0,0,
        0x14,4,6,1,5,
        0xd,5,2,0,0,0,
        0x12,5,2,0,
        0x13,6,7,0,
        0x16,6,0,0,
    };
    for (unsigned i=0;i<sizeof(commands)/sizeof(UINT);++i) buffer[i]=commands[i];
    if (batch(channel,sizeof(commands),&count,&retry) || retry || count!=21) ExitProcess(4);
    if (section(channel,1,4096,&handle) || !handle) ExitProcess(5);
    UINT *data=MapViewOfFile(handle,FILE_MAP_READ|FILE_MAP_WRITE,0,0,4096);
    if (!data || !CloseHandle(handle)) ExitProcess(6);
    data[0]=42;
    buffer[0]=0x17; buffer[1]=4; buffer[2]=6;
    if (batch(channel,12,&count,&retry) || count!=1 || !batch(channel,12,&count,&retry)) ExitProcess(10);
    buffer[2]=0;
    if (batch(channel,12,&count,&retry)) ExitProcess(12);
    buffer[2]=5;
    if (!batch(channel,12,&count,&retry)) ExitProcess(13);
    buffer[0]=0x11; buffer[1]=3; buffer[2]=13; buffer[3]=UINT_MAX;
    if (!batch(channel,16,&count,&retry)) ExitProcess(11);
    buffer[0]=4; buffer[1]=1;
    buffer[2]=4; buffer[3]=201;
    if (!batch(channel,16,&count,&retry)) ExitProcess(9);
    /* A failed batch must preserve the earlier binding on the first page. */
    if (batch(channel,8,&count,&retry) || count!=1 || !section(channel,1,4096,&handle)) ExitProcess(7);
    buffer[0]=2; buffer[1]=7; buffer[2]=0x68; buffer[3]=2;
    if (!batch(channel,16,&count,&retry)) ExitProcess(17);
    buffer[3]=1;
    if (batch(channel,16,&count,&retry) || count!=1) ExitProcess(18);
    buffer[0]=9; buffer[1]=3;
    if (!batch(channel,16,&count,&retry)) ExitProcess(19);
    buffer[1]=7;
    if (!batch(channel,20,&count,&retry) || batch(channel,16,&count,&retry) ||
        !buffer[2] || buffer[3] || count!=1) ExitProcess(20);
    HANDLE shared=(HANDLE)(UINT_PTR)buffer[2];
    UINT peer=0,*commands2=NULL;
    if (create(&peer,&size,&commands2) || !peer || !commands2) ExitProcess(21);
    commands2[0]=3; commands2[1]=1; commands2[2]=buffer[2];
    commands2[3]=0; commands2[4]=0x67; commands2[5]=0;
    if (!batch(peer,24,&count,&retry)) ExitProcess(22);
    commands2[4]=0x68;
    if (batch(peer,24,&count,&retry) || !CloseHandle(shared) || destroy(peer)) ExitProcess(23);
    if (create_shared(0xb4,&shared) || !shared) ExitProcess(26);
    buffer[0]=3; buffer[1]=8; buffer[2]=(UINT)(UINT_PTR)shared;
    buffer[3]=0; buffer[4]=0xb4; buffer[5]=2;
    if (!batch(channel,24,&count,&retry)) ExitProcess(27);
    buffer[5]=1;
    if (batch(channel,24,&count,&retry) || !CloseHandle(shared)) ExitProcess(28);
    DWORD (WINAPI *clock_wait)(DWORD,const HANDLE *,DWORD)=(void *)GetProcAddress(u,"NtDCompositionWaitForCompositorClock");
    HANDLE wake=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (!clock_wait || !wake || clock_wait(0,NULL,0)!=WAIT_TIMEOUT ||
        clock_wait(0,NULL,100)!=0 || clock_wait(1,&wake,100)!=1 ||
        !SetEvent(wake) || clock_wait(1,&wake,100)!=0 ||
        WaitForSingleObject(wake,0)!=WAIT_TIMEOUT || !CloseHandle(wake)) ExitProcess(30);
    HANDLE event=CreateEventW(NULL,FALSE,FALSE,NULL),copy=NULL;
    UINT sequence=0;
    if (!event || !DuplicateHandle(GetCurrentProcess(),event,GetCurrentProcess(),&copy,0,FALSE,DUPLICATE_SAME_ACCESS) ||
        set_event(channel,event) || !CloseHandle(event) || !set_event(channel,event) ||
        WaitForSingleObject(copy,0)!=WAIT_TIMEOUT || WaitForSingleObjectEx(copy,0,TRUE)!=WAIT_TIMEOUT) ExitProcess(14);
    if (commit(channel,&sequence,&retry,0,0) || sequence!=1 || retry ||
        WaitForSingleObjectEx(copy,0,TRUE)!=WAIT_OBJECT_0) ExitProcess(15);
    if (set_event(channel,NULL) || commit(channel,&sequence,&retry,0,0) || sequence!=2 ||
        WaitForSingleObject(copy,0)!=WAIT_TIMEOUT || !CloseHandle(copy)) ExitProcess(16);
    UINT64 first=0,last=0,current=0;
    if (batch_frame(channel,1,&first) || batch_frame(channel,2,&last) || !first || last<=first ||
        frame(2,&current) || current!=last || !frame(3,&current) || !batch_frame(channel,3,&current)) ExitProcess(29);
    if (sync(channel) || destroy(channel) || !sync(channel) || !destroy(channel) || data[0]!=42 || !UnmapViewOfFile(data)) ExitProcess(8);
    ExitProcess(42);
}
