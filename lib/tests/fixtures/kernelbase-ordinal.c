#include <windows.h>

__declspec(dllimport) LONG WINAPI RtlCompareUnicodeStrings(LPCWCH,SIZE_T,LPCWCH,SIZE_T,BOOLEAN);

#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define CHECK(test, code) do { if (!(test)) ExitProcess(code); } while (0)
#include "wine-ordinal-tests.inc"

void start(void)
{
    const DWORD sentinel=0xface17ab;
    const WCHAR left[]={L'a',0,L'b'};
    const WCHAR right[]={L'a',0,L'c'};
    const WCHAR value[]={0,L'b'};
    static const struct {
        const WCHAR *a,*b;
        int a_size,b_size;
        BOOL fold;
        int result;
    } compare[]={
        {L"test",L"TeSt",-1,-1,FALSE,CSTR_GREATER_THAN},
        {L"TeSt",L"test",-1,-1,FALSE,CSTR_LESS_THAN},
        {L"test",L"TeSt",-1,-1,TRUE,CSTR_EQUAL},
        {L"test",L"TeSt",3,-1,TRUE,CSTR_LESS_THAN},
        {L"test",L"TeSt",-1,3,TRUE,CSTR_GREATER_THAN},
        {L"bill's",L"bills",-1,-1,FALSE,CSTR_LESS_THAN},
        {L"é",L"É",1,1,TRUE,CSTR_EQUAL},
        {L"élan",L"e\u0301lan",-1,-1,TRUE,CSTR_GREATER_THAN},
        {L"\U0001f4c1",L"\U0001f4c2",2,2,TRUE,CSTR_LESS_THAN},
        {L"길",L"길",0,1,FALSE,CSTR_LESS_THAN},
    };
    SetLastError(sentinel);
    CHECK(CompareStringOrdinal(NULL,0,L"x",1,FALSE)==0 &&
          GetLastError()==ERROR_INVALID_PARAMETER,1);
    SetLastError(sentinel);
    CHECK(CompareStringOrdinal(L"x",1,NULL,0,TRUE)==0 &&
          GetLastError()==ERROR_INVALID_PARAMETER,2);
    for (unsigned i=0;i<ARRAY_SIZE(compare);++i) {
        SetLastError(sentinel);
        CHECK(CompareStringOrdinal(compare[i].a,compare[i].a_size,compare[i].b,compare[i].b_size,
              compare[i].fold)==compare[i].result && GetLastError()==sentinel,10+i);
    }
    CHECK(RtlCompareUnicodeStrings(left,3,right,3,TRUE)<0 &&
          CompareStringOrdinal(left,3,right,3,TRUE)==CSTR_LESS_THAN &&
          CompareStringOrdinal(left,-1,right,-1,FALSE)==CSTR_EQUAL,20);
    for (unsigned i=0;i<ARRAY_SIZE(tests);++i) {
        SetLastError(sentinel);
        CHECK(FindStringOrdinal(tests[i].flag,tests[i].src,tests[i].src_size,tests[i].val,
              tests[i].val_size,tests[i].ignore_case)==tests[i].ret &&
              GetLastError()==tests[i].err,50+i);
    }
    SetLastError(sentinel);
    CHECK(FindStringOrdinal(FIND_FROMEND,L"\U0001f4c1É\U0001f4c2é",-1,L"é",1,TRUE)==5 &&
          GetLastError()==ERROR_SUCCESS,100);
    CHECK(FindStringOrdinal(FIND_FROMSTART,left,3,value,2,FALSE)==1 &&
          GetLastError()==ERROR_SUCCESS,101);
    CHECK(FindStringOrdinal(FIND_FROMSTART,L"x",-2,L"x",1,FALSE)==-1 &&
          GetLastError()==ERROR_INVALID_PARAMETER,102);
    CHECK(FindStringOrdinal(FIND_FROMSTART,L"x",1,L"x",-2,FALSE)==-1 &&
          GetLastError()==ERROR_INVALID_PARAMETER,103);
    CHECK(FindStringOrdinal(FIND_FROMSTART|FIND_FROMEND,L"x",1,L"x",1,FALSE)==-1 &&
          GetLastError()==ERROR_INVALID_FLAGS,104);
    ExitProcess(42);
}
