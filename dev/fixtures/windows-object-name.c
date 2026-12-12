#include <windows.h>
#include <winternl.h>
#include <ntstatus.h>

typedef NTSTATUS (NTAPI *query_object)(HANDLE,OBJECT_INFORMATION_CLASS,void *,ULONG,ULONG *);
static const OBJECT_INFORMATION_CLASS name_information=(OBJECT_INFORMATION_CLASS)1;
static const WCHAR event_name[]=L"Local\\ExecuteQueryEvent-\x03a9";
static const WCHAR object_name[]=L"\\BaseNamedObjects\\ExecuteQueryEvent-\x03a9";

static void check_named_event(query_object query,HANDLE event)
{
    struct {
        UNICODE_STRING name;
        WCHAR text[ARRAYSIZE(object_name)+1];
    } storage={0};
    const ULONG required=sizeof(storage.name)+sizeof(object_name);
    ULONG length=0;
    if (query(event,name_information,NULL,0,&length)!=STATUS_INFO_LENGTH_MISMATCH ||
        length!=required)
        ExitProcess(3);
    length=0;
    if (query(event,name_information,&storage,sizeof(storage.name)-1,&length)!=STATUS_INFO_LENGTH_MISMATCH ||
        length!=required)
        ExitProcess(4);
    length=0;
    if (query(event,name_information,&storage,sizeof(storage.name),&length)!=STATUS_INFO_LENGTH_MISMATCH ||
        length!=required)
        ExitProcess(5);
    length=0;
    if (query(event,name_information,&storage,required-sizeof(WCHAR),&length)!=STATUS_INFO_LENGTH_MISMATCH ||
        length!=required)
        ExitProcess(6);

    storage.text[ARRAYSIZE(object_name)-1]=0x5555;
    storage.text[ARRAYSIZE(object_name)]=0xaaaa;
    length=0;
    if (query(event,name_information,&storage,required,&length)!=STATUS_SUCCESS ||
        length!=required || storage.name.Buffer!=storage.text ||
        storage.name.Length!=sizeof(object_name)-sizeof(WCHAR) ||
        storage.name.MaximumLength!=sizeof(object_name) ||
        storage.text[ARRAYSIZE(object_name)]!=0xaaaa)
        ExitProcess(7);
    for (unsigned i=0;i<ARRAYSIZE(object_name);++i)
        if (storage.name.Buffer[i]!=object_name[i]) ExitProcess(8);
}

void start(void)
{
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    query_object query=ntdll ? (void *)GetProcAddress(ntdll,"NtQueryObject") : NULL;
    if (!query) ExitProcess(1);
    HANDLE named=CreateEventW(NULL,FALSE,FALSE,event_name);
    HANDLE unnamed=CreateEventW(NULL,FALSE,FALSE,NULL);
    HANDLE self=GetCurrentProcess(),duplicate=NULL;
    if (!named || !unnamed || !DuplicateHandle(self,named,self,&duplicate,0,FALSE,DUPLICATE_SAME_ACCESS) ||
        !duplicate || duplicate==named)
        ExitProcess(2);

    check_named_event(query,named);
    UNICODE_STRING name={0};
    if (!CloseHandle(named) ||
        query(named,name_information,&name,sizeof(name),NULL)!=STATUS_INVALID_HANDLE)
        ExitProcess(9);
    check_named_event(query,duplicate);
    if (!CloseHandle(duplicate) ||
        query(duplicate,name_information,&name,sizeof(name),NULL)!=STATUS_INVALID_HANDLE)
        ExitProcess(10);

    ULONG length=0;
    if (query(unnamed,name_information,NULL,0,&length)!=STATUS_INFO_LENGTH_MISMATCH ||
        length!=sizeof(name))
        ExitProcess(11);
    name=(UNICODE_STRING){.Length=2,.MaximumLength=4,.Buffer=(WCHAR *)1};
    length=0;
    if (query(unnamed,name_information,&name,sizeof(name),&length)!=STATUS_SUCCESS ||
        length!=sizeof(name) || name.Length || name.MaximumLength || name.Buffer ||
        !CloseHandle(unnamed))
        ExitProcess(12);
    ExitProcess(42);
}
