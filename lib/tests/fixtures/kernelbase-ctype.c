#include <windows.h>

#define CHECK(test, code) do { if (!(test)) ExitProcess(code); } while (0)

/* Test-only full reference for all UTF-16 code units, in CT_CTYPE1/2/3 order. */
static const WORD reference[65536][3]={
#include "wine-ctype-reference.inc"
};

static WCHAR input[65536];
static WORD output[65536];

void start(void)
{
    const DWORD sentinel=0xface17ab;
    WORD types[5]={0xffff,0xffff,0xffff,0xffff,0xffff};
    const WCHAR counted[]={L'A',0,L'한'};
    const WCHAR surrogate_pair[]={0xd800,0xdc00,0};
    WCHAR alias[]=L"unchanged";

    SetLastError(sentinel);
    CHECK(!GetStringTypeW(CT_CTYPE1,NULL,0,types) &&
          GetLastError()==ERROR_INVALID_PARAMETER && types[0]==0xffff,1);
    CHECK(!GetStringTypeW(CT_CTYPE1,L"A",1,NULL) && GetLastError()==ERROR_INVALID_PARAMETER,2);
    CHECK(!GetStringTypeW(CT_CTYPE1,alias,-1,(WORD *)alias) &&
          GetLastError()==ERROR_INVALID_PARAMETER && alias[0]==L'u',3);
    CHECK(!GetStringTypeW(CT_CTYPE1|CT_CTYPE3,L"A",1,types) &&
          GetLastError()==ERROR_INVALID_PARAMETER && types[0]==0xffff,4);

    SetLastError(sentinel);
    CHECK(GetStringTypeW(CT_CTYPE1,L"A",0,types) && types[0]==0xffff &&
          GetLastError()==sentinel,5);
    CHECK(GetStringTypeW(CT_CTYPE1,counted,3,types) && types[0]==reference[L'A'][0] &&
          types[1]==reference[0][0] && types[2]==reference[L'한'][0] &&
          types[3]==0xffff && GetLastError()==sentinel,6);
    types[2]=0xffff;
    CHECK(GetStringTypeW(CT_CTYPE1,counted,-1,types) && types[1]==reference[0][0] &&
          types[2]==0xffff && GetLastError()==sentinel,7);
    types[1]=0xffff;
    CHECK(GetStringTypeW(CT_CTYPE1,counted,-7,types) && types[1]==reference[0][0] &&
          types[2]==0xffff && GetLastError()==sentinel,8);
    CHECK(GetStringTypeW(CT_CTYPE3,surrogate_pair,2,types) &&
          types[0]==C3_HIGHSURROGATE && types[1]==C3_LOWSURROGATE && types[2]==0xffff,9);
    CHECK(GetStringTypeW(CT_CTYPE3,L"ـ",1,types) && (types[0]&C3_KASHIDA),10);

    const DWORD info[]={CT_CTYPE1,CT_CTYPE2,CT_CTYPE3};
    for (unsigned i=0;i<65536;++i) input[i]=(WCHAR)i;
    for (unsigned type=0;type<3;++type) {
        CHECK(GetStringTypeW(info[type],input,65536,output),20+type);
        for (unsigned i=0;i<65536;++i)
            CHECK(output[i]==reference[i][type],100+(int)i+(int)(type*65536));
    }
    ExitProcess(42);
}
