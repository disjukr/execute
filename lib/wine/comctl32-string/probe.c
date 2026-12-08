#include <windows.h>
BOOL WINAPI execute_Str_SetPtrW(WCHAR **,const WCHAR *);
static BOOL matches(const WCHAR *a,const WCHAR *b)
{
    if (!a || !b) return FALSE;
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}

void start(void)
{
    HANDLE heap=GetProcessHeap();
    WCHAR local[]=L"original";
    WCHAR *text=NULL;
    const WCHAR *cmd=GetCommandLineW(),*end=cmd;
    while (*end) ++end;
    BOOL fault=end>cmd && end[-1]==L'1';
    if (execute_Str_SetPtrW(NULL,local) || execute_Str_SetPtrW(NULL,NULL) ||
        !execute_Str_SetPtrW(&text,NULL) || text) ExitProcess(1);
    if (!execute_Str_SetPtrW(&text,local) || text==local || !matches(text,L"original") ||
        !HeapValidate(heap,0,text)) ExitProcess(2);
    local[0]=L'X';
    if (!matches(text,L"original")) ExitProcess(3);
    const WCHAR *previous=text;
    if (!execute_Str_SetPtrW(&text,text) || !matches(text,L"original") ||
        HeapValidate(heap,0,previous)) ExitProcess(4);
    previous=text;
    if (!execute_Str_SetPtrW(&text,text+3) || !matches(text,L"ginal") ||
        HeapValidate(heap,0,previous)) ExitProcess(5);
    WCHAR utf16[]={0xd83d,0xde00,0xd800,0xd55c,0};
    previous=text;
    if (!execute_Str_SetPtrW(&text,utf16) || !matches(text,utf16) ||
        HeapValidate(heap,0,previous)) ExitProcess(6);
    previous=text;
    if (!execute_Str_SetPtrW(&text,L"") || !text || *text || HeapValidate(heap,0,previous))
        ExitProcess(7);
    previous=text;
    if (!execute_Str_SetPtrW(&text,NULL) || text || HeapValidate(heap,0,previous))
        ExitProcess(8);
    text=LocalAlloc(LPTR,32);
    previous=text;
    if (!text || !execute_Str_SetPtrW(&text,L"local") || !matches(text,L"local") ||
        HeapValidate(heap,0,previous) || LocalFree(text)) ExitProcess(9);
    text=local;
    if (execute_Str_SetPtrW(&text,L"invalid") || execute_Str_SetPtrW(&text,NULL) ||
        text!=local || !matches(local,L"Xriginal")) ExitProcess(10);
    HLOCAL movable=LocalAlloc(LHND,4);
    if (!movable) ExitProcess(11);
    text=movable;
    if (execute_Str_SetPtrW(&text,NULL) || text!=movable || LocalFree(movable)) ExitProcess(12);

    text=NULL;
    if (!execute_Str_SetPtrW(&text,L"small")) ExitProcess(13);
    previous=text;
    const WCHAR *larger=L"long enough for a separate allocation";
    BOOL replaced=execute_Str_SetPtrW(&text,larger);
    if (fault ? (replaced || text!=previous || !matches(text,L"small") ||
                 !HeapValidate(heap,0,previous))
              : (!replaced || !matches(text,larger) || HeapValidate(heap,0,previous)))
        ExitProcess(14);
    if (!execute_Str_SetPtrW(&text,NULL) || text) ExitProcess(15);
    ExitProcess(42);
}
