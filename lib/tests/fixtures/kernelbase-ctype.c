#include <windows.h>

#define CHECK(test, code) do { if (!(test)) ExitProcess(code); } while (0)

/* Test-only full reference for all UTF-16 code units, in CT_CTYPE1/2/3 order. */
static const WORD reference[65536][3]={
#include "wine-ctype-reference.inc"
};

static WCHAR input[65536];
static WORD output[65536];

static BOOL same_text(const WCHAR *a,const WCHAR *b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}

static void check_script_types(DWORD sentinel)
{
    HMODULE base=GetModuleHandleW(L"kernelbase.dll");
    int (WINAPI *scripts)(DWORD,const WCHAR *,int,WCHAR *,int)=(void *)GetProcAddress(base,"GetStringScripts");
    BOOL (WINAPI *alnum)(CHAR)=(void *)GetProcAddress(base,"IsCharAlphaNumericA");
    CHECK(scripts && alnum && alnum('Q') && alnum('7') && !alnum('!') &&
        (GetACP()!=1252 || alnum((CHAR)0xe9)),11);
    BOOL (WINAPI *alnum_w)(WCHAR)=(void *)GetProcAddress(base,"IsCharAlphaNumericW");
    BOOL (WINAPI *alpha_w)(WCHAR)=(void *)GetProcAddress(base,"IsCharAlphaW");
    BOOL (WINAPI *lower_w)(WCHAR)=(void *)GetProcAddress(base,"IsCharLowerW");
    BOOL (WINAPI *upper_w)(WCHAR)=(void *)GetProcAddress(base,"IsCharUpperW");
    SetLastError(sentinel);
    CHECK(alnum_w && alnum_w(L'한') && alnum_w(L'５') && !alnum_w(L'_') &&
        !alnum_w(0xd800) && !alnum_w(0) && GetLastError()==sentinel,18);
    CHECK(alpha_w && alpha_w(L'한') && alpha_w(L'Ж') && !alpha_w(L'５') &&
        lower_w && lower_w(L'é') && !lower_w(L'É') && !lower_w(L'한') &&
        upper_w && upper_w(L'Ж') && !upper_w(L'ж') && !upper_w(L'5') &&
        GetLastError()==sentinel,19);
    WCHAR tags[32]=L"sentinel";
    SetLastError(sentinel);
    CHECK(scripts(0,L"a\x0416",2,NULL,0)==11 &&
        scripts(0,L"a\x0416",2,tags,32)==11 && same_text(tags,L"Cyrl;Latn;") &&
        GetLastError()==sentinel,12);
    CHECK(scripts(1,L"a\x0303!\xf000",4,tags,32)==21 &&
        same_text(tags,L"Zyyy;Qaai;Latn;Zzzz;"),13);
    CHECK(scripts(0,L"\xd801\xdc00",2,tags,32)==6 && same_text(tags,L"Dsrt;"),14);
    CHECK(scripts(0,L"a",1,tags,2)==0 && same_text(tags,L"L") &&
        GetLastError()==ERROR_INSUFFICIENT_BUFFER,15);
    CHECK(scripts(2,L"a",1,tags,32)==0 && GetLastError()==ERROR_INVALID_FLAGS &&
        same_text(tags,L"L"),16);
    CHECK(scripts(0,NULL,0,tags,32)==0 && GetLastError()==ERROR_INVALID_PARAMETER,17);
}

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
    check_script_types(sentinel);

    const DWORD info[]={CT_CTYPE1,CT_CTYPE2,CT_CTYPE3};
    for (unsigned i=0;i<65536;++i) input[i]=(WCHAR)i;
    for (unsigned type=0;type<3;++type) {
        CHECK(GetStringTypeW(info[type],input,65536,output),20+type);
        for (unsigned i=0;i<65536;++i)
            CHECK(output[i]==reference[i][type],100+(int)i+(int)(type*65536));
    }
    ExitProcess(42);
}
