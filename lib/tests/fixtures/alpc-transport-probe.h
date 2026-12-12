#include "thread-token-probe.h"

struct transport_name { USHORT length,capacity; const WCHAR *text; };
struct transport_message {
    USHORT data_length,total_length,type,data_offset;
    ULONG_PTR process,thread;
    ULONG id,padding;
    ULONG_PTR view;
    DWORD data;
};

static LONG (WINAPI *connect_alpc)(HANDLE *,void *,void *,void *,DWORD,void *,
    struct transport_message *,SIZE_T *,void *,void *,LARGE_INTEGER *);
static LONG (WINAPI *exchange_alpc)(HANDLE,DWORD,struct transport_message *,void *,
    struct transport_message *,SIZE_T *,void *,LARGE_INTEGER *);
static const WCHAR transport_port_name[]=L"\\BaseNamedObjects\\ExecuteGuestAlpcTransport";

static DWORD WINAPI run_alpc_client(void *port_attributes)
{
    struct transport_name name={sizeof(transport_port_name)-2,sizeof(transport_port_name),transport_port_name};
    LARGE_INTEGER timeout={.QuadPart=-30000000};
    struct transport_message record={.total_length=40};
    HANDLE client=NULL;
    SIZE_T size=40;
    struct {
        ULONG flags;
        SECURITY_QUALITY_OF_SERVICE qos;
        SIZE_T maximum,reserved[6];
    } settings={0x70000,{sizeof(SECURITY_QUALITY_OF_SERVICE),SecurityIdentification},sizeof(record)};
    struct {
        ULONG allocated,valid,flags,padding;
        void *qos;
        HANDLE context;
    } security={0x80000000,0x80000000,0,0,NULL,(HANDLE)-2};
    if (connect_alpc(&client,port_attributes ? port_attributes : &name,NULL,&settings,0x20000,NULL,&record,&size,&security,NULL,&timeout) ||
        !client || size!=40 || record.type!=2 || !record.id) ExitProcess(169);
    record=(struct transport_message){.data_length=4,.total_length=44,.data=0xaabbccdd};
    if (exchange_alpc(client,0,&record,NULL,NULL,NULL,NULL,NULL)) ExitProcess(170);
    size=sizeof(record);
    if (exchange_alpc(client,0,NULL,NULL,&record,&size,NULL,&timeout) || size!=44 ||
        record.type!=2 || record.data!=0x12345678) ExitProcess(171);
    record=(struct transport_message){.data_length=4,.total_length=44,.data=42};
    size=sizeof(record);
    if (exchange_alpc(client,0x20000,&record,NULL,&record,&size,NULL,&timeout) ||
        size!=44 || record.type!=2 || record.data!=43) ExitProcess(171);
    /* The independent request sent before our reply stays on the port. */
    size=sizeof(record);
    if (WaitForSingleObject(client,0)!=WAIT_OBJECT_0 ||
        exchange_alpc(client,0,NULL,NULL,&record,&size,NULL,&timeout) ||
        size!=44 || record.type!=1 || record.data!=81 || !CloseHandle(client)) ExitProcess(178);
    return 0;
}

static void check_alpc_connection(BOOL extended)
{
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    LONG (WINAPI *create)(HANDLE *,void *,void *)=(void *)GetProcAddress(ntdll,"NtAlpcCreatePort");
    LONG (WINAPI *accept)(HANDLE *,HANDLE,DWORD,void *,void *,ULONG_PTR,struct transport_message *,void *,BOOLEAN)=
        (void *)GetProcAddress(ntdll,"NtAlpcAcceptConnectPort");
    LONG (WINAPI *identify)(HANDLE,void *,void *)=(void *)GetProcAddress(ntdll,"NtAlpcImpersonateClientOfPort");
    LONG (WINAPI *open_token)(HANDLE,DWORD,BOOLEAN,HANDLE *)=(void *)GetProcAddress(ntdll,"NtOpenThreadToken");
    LONG (WINAPI *set_info)(HANDLE,DWORD,void *,DWORD)=(void *)GetProcAddress(ntdll,"NtSetInformationThread");
    connect_alpc=(void *)GetProcAddress(ntdll,extended ? "NtAlpcConnectPortEx" : "NtAlpcConnectPort");
    exchange_alpc=(void *)GetProcAddress(ntdll,"NtAlpcSendWaitReceivePort");
    struct transport_name name={sizeof(transport_port_name)-2,sizeof(transport_port_name),transport_port_name};
    struct { ULONG size; HANDLE root; const void *name; ULONG flags; void *security,*qos; } attrs={
        sizeof(attrs),NULL,&name,0x40,NULL,NULL
    };
    HANDLE listener=NULL,server=NULL;
    if (!create || !accept || !identify || !open_token || !set_info || !connect_alpc || !exchange_alpc ||
        create(&listener,&attrs,NULL) || !listener)
        ExitProcess(172);
    if (extended) {
        SECURITY_DESCRIPTOR_RELATIVE descriptor={.Revision=1,.Control=SE_SELF_RELATIVE|SE_DACL_PRESENT};
        HANDLE denied=NULL;
        LARGE_INTEGER zero={0};
        if (connect_alpc(&denied,&attrs,NULL,NULL,0,&descriptor,NULL,NULL,NULL,NULL,&zero)!=(LONG)0xc00000bb ||
            denied || WaitForSingleObject(listener,0)!=WAIT_TIMEOUT) ExitProcess(172);
    }
    HANDLE thread=CreateThread(NULL,0,run_alpc_client,extended ? &attrs : NULL,0,NULL);
    if (!thread) ExitProcess(173);
    LARGE_INTEGER timeout={.QuadPart=-30000000};
    struct transport_message record={0};
    SIZE_T size=sizeof(record);
    if (exchange_alpc(listener,0,NULL,NULL,&record,&size,NULL,&timeout) || size!=40 || record.type!=10 ||
        !record.id || record.process!=GetCurrentProcessId() || record.thread==GetCurrentThreadId()) ExitProcess(174);
    HANDLE token=NULL,empty=NULL;
    struct transport_message wrong=record;
    wrong.id++;
    if (!identify(listener,&wrong,NULL) || identify(listener,&record,NULL)) ExitProcess(174);
    check_identification_token();
    if (identify(listener,&record,NULL) || open_token(GetCurrentThread(),TOKEN_QUERY,TRUE,&token) || !token ||
        set_info(GetCurrentThread(),5,&empty,sizeof(empty)) || !CloseHandle(token) ||
        open_token(GetCurrentThread(),TOKEN_QUERY,TRUE,&token)!=(LONG)0xc000007c ||
        accept(&server,listener,0,NULL,NULL,0x123456789ULL,&record,NULL,TRUE) || !server ||
        !identify(listener,&record,NULL)) ExitProcess(174);
    size=40;
    if (exchange_alpc(server,0,NULL,NULL,&record,&size,NULL,&timeout)!=(LONG)0xc0000023 || size!=44)
        ExitProcess(175);
    size=sizeof(record);
    if (exchange_alpc(server,0,NULL,NULL,&record,&size,NULL,&timeout) ||
        size!=44 || record.type!=1 || record.data!=0xaabbccdd) ExitProcess(176);
    record.data=0x12345678;
    if (exchange_alpc(server,0x10000,&record,NULL,NULL,NULL,NULL,NULL)) ExitProcess(177);
    struct {
        ULONG allocated,valid;
        ULONG_PTR port,message;
        ULONG sequence,id,callback,pad;
    } attrs_reply={0x20000000};
    size=sizeof(record);
    if (exchange_alpc(listener,0,NULL,NULL,&record,&size,&attrs_reply,&timeout) ||
        size!=44 || record.data!=42 || attrs_reply.valid!=0x20000000 ||
        attrs_reply.port!=0x123456789ULL || attrs_reply.id!=record.id ||
        !attrs_reply.sequence || WaitForSingleObject(server,0)!=WAIT_TIMEOUT) ExitProcess(177);
    struct transport_message wake={.total_length=40};
    if (exchange_alpc(listener,0x10000,&wake,NULL,NULL,NULL,NULL,NULL)) ExitProcess(177);
    struct transport_message independent={.data_length=4,.total_length=44,.data=81};
    if (exchange_alpc(server,0,&independent,NULL,NULL,NULL,NULL,NULL)) ExitProcess(178);
    record.data++;
    if (exchange_alpc(listener,0x10000,&record,NULL,NULL,NULL,NULL,NULL) ||
        exchange_alpc(listener,0,NULL,NULL,&wake,&size,NULL,&timeout) || wake.type!=3 ||
        WaitForSingleObject(thread,3000)!=WAIT_OBJECT_0 || !CloseHandle(thread) ||
        !CloseHandle(server) || !CloseHandle(listener)) ExitProcess(177);
}

static void check_alpc_transport(void)
{
    check_alpc_connection(FALSE);
    check_alpc_connection(TRUE);
}
