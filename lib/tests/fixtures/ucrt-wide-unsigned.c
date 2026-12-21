#include <windows.h>
#include <errno.h>
#include <locale.h>
#include <time.h>

__declspec(dllimport) unsigned __int64 __cdecl _wcstoui64(const WCHAR *,WCHAR **,int);

#define CHECK(test,code) do { if (!(test)) ExitProcess(code); } while (0)

static void check_wide_ctype(void)
{
#define CLASSIFIER(name,yes,no) {#name, "_" #name "_l", "_o_" #name, yes, no}
    static const struct { const char *name, *localized, *alias; WCHAR yes, no; } tests[]={
        CLASSIFIER(iswalnum,'6','!'), CLASSIFIER(iswalpha,L'한','6'), CLASSIFIER(iswblank,'\t','\n'),
        CLASSIFIER(iswcntrl,'\r',' '), CLASSIFIER(iswdigit,'8','a'), CLASSIFIER(iswgraph,'#',' '),
        CLASSIFIER(iswlower,'b','B'), CLASSIFIER(iswprint,' ','\n'), CLASSIFIER(iswpunct,'.','c'),
        CLASSIFIER(iswspace,'\n','3'), CLASSIFIER(iswupper,'Z','z'), CLASSIFIER(iswxdigit,'F','G'),
    };
#undef CLASSIFIER
    HMODULE crt=GetModuleHandleW(L"ucrtbase.dll");
    void *(__cdecl *create)(int,const char *)=(void *)GetProcAddress(crt,"_create_locale");
    void (__cdecl *release)(void *)=(void *)GetProcAddress(crt,"_free_locale");
    int (__cdecl *type)(WCHAR,WORD,void *)=(void *)GetProcAddress(crt,"_iswctype_l");
    WCHAR (__cdecl *lower)(WCHAR,void *)=(void *)GetProcAddress(crt,"_towlower_l");
    WCHAR (__cdecl *upper)(WCHAR,void *)=(void *)GetProcAddress(crt,"_towupper_l");
    int (__cdecl *lower_byte)(int,void *)=(void *)GetProcAddress(crt,"_tolower_l");
    int (__cdecl *upper_byte)(int,void *)=(void *)GetProcAddress(crt,"_toupper_l");
    CHECK(create && release && type && lower && upper && lower_byte && upper_byte,13);
    void *c=create(LC_ALL,"C"), *utf8=create(LC_CTYPE,"en-US.UTF-8");
    CHECK(c && utf8,14);
    for (unsigned i=0;i<ARRAYSIZE(tests);++i) {
        int (__cdecl *test)(WCHAR,void *)=(void *)GetProcAddress(crt,tests[i].localized);
        int (__cdecl *plain)(WCHAR)=(void *)GetProcAddress(crt,tests[i].name);
        CHECK(test && plain && test(tests[i].yes,c) && !test(tests[i].no,utf8) && !test(0xffff,NULL),20+i);
        CHECK(test(tests[i].yes,c)==plain(tests[i].yes) && !plain(tests[i].no) &&
              GetProcAddress(crt,tests[i].alias)==(FARPROC)plain,50+i);
    }
    CHECK(type('F',C1_XDIGIT|C1_UPPER,c)==(C1_XDIGIT|C1_UPPER) && !type(0xffff,0xffff,utf8),32);
    CHECK(lower('A',NULL)=='a' && upper('m',c)=='M' && lower(L'Ä',c)==L'Ä',33);
    CHECK(lower(L'Ä',utf8)==L'ä' && upper(L'ω',utf8)==L'Ω' && upper(0xffff,utf8)==0xffff,34);
    CHECK(GetProcAddress(crt,"_o__iswctype_l")==GetProcAddress(crt,"_iswctype_l") &&
          GetProcAddress(crt,"_o__towupper_l")==GetProcAddress(crt,"_towupper_l") &&
          GetProcAddress(crt,"_o__towlower_l")==GetProcAddress(crt,"_towlower_l"),35);
    CHECK(lower_byte('A',c)=='a' && upper_byte('m',utf8)=='M' &&
          lower_byte(-1,NULL)==-1 && upper_byte(0xc3,utf8)==0xc3,36);
    release(c);
    release(utf8);
}

static void check_multibyte(void)
{
    HMODULE crt=GetModuleHandleW(L"ucrtbase.dll");
    char *(__cdecl *select_locale)(int,const char *)=(void *)GetProcAddress(crt,"setlocale");
    int *(__cdecl *error)(void)=(void *)GetProcAddress(crt,"_errno");
    int (__cdecl *convert)(WCHAR *,const char *,size_t,void *)=(void *)GetProcAddress(crt,"_mbtowc_l");
    size_t (__cdecl *length)(const char *,size_t,UINT64 *)=(void *)GetProcAddress(crt,"mbrlen");
    size_t (__cdecl *decode)(WCHAR *,const char **,size_t,UINT64 *)=(void *)GetProcAddress(crt,"mbsrtowcs");
    size_t (__cdecl *encode)(char *,const WCHAR **,size_t,UINT64 *)=(void *)GetProcAddress(crt,"wcsrtombs");
    int (__cdecl *single)(size_t *,char *,size_t,WCHAR,UINT64 *)=(void *)GetProcAddress(crt,"wcrtomb_s");
    CHECK(select_locale && error && convert && length && decode && encode && single,70);

    const char utf8[]="A\xed\x95\x9c!", *p=utf8;
    const WCHAR wide[]=L"A한!", *w=wide;
    WCHAR text[8];
    char bytes[16];
    UINT64 state=0;
    size_t written;
    CHECK(select_locale(LC_ALL,"C") && convert(text,utf8+1,3,NULL)==1 && *text==0xed,71);
    CHECK(encode(bytes,&w,3,&state)==(size_t)-1 && w==wide+1 && *error()==EILSEQ,72);
    w=wide;
    CHECK(select_locale(LC_ALL,"en-US.UTF-8") && convert(text,p+1,3,NULL)==3 && *text==L'한',73);
    CHECK(length(p+1,1,&state)==(size_t)-2 && state==0x200030000000dULL,74);
    CHECK(length(p+2,2,&state)==2 && !state,75);
    CHECK(decode(NULL,&p,0,&state)==3 && p==utf8,76);
    CHECK(decode(text,&p,2,&state)==2 && p==utf8+4 && text[0]=='A' && text[1]==L'한',77);
    CHECK(decode(text,&p,2,&state)==1 && !p && text[0]=='!' && !text[1],78);
    CHECK(encode(NULL,&w,0,&state)==5 && w==wide,79);
    CHECK(encode(bytes,&w,3,&state)==1 && w==wide+1 && bytes[0]=='A',80);
    CHECK(encode(bytes,&w,5,&state)==4 && !w && bytes[3]=='!' && !bytes[4],81);
    CHECK(!single(&written,bytes,sizeof(bytes),L'한',&state) && written==3 &&
          (BYTE)bytes[0]==0xed && (BYTE)bytes[1]==0x95 && (BYTE)bytes[2]==0x9c,82);

    const char pair[]="\xf0\x9f\x98\x84";
    p=pair;
    CHECK(decode(text,&p,1,&state)==0 && p==pair,83);
    CHECK(decode(text,&p,3,&state)==2 && !p && text[0]==0xd83d && text[1]==0xde04 && !text[2],84);
    CHECK(convert(text,pair,4,NULL)==4 && text[0]==0xfffd,85);
    p="\xed\xa0\x80";
    CHECK(decode(text,&p,3,&state)==(size_t)-1 && *error()==EILSEQ && !state,86);
    CHECK(!single(NULL,bytes,sizeof(bytes),L'A',&state) && bytes[0]=='A',88);
    CHECK(!single(&written,bytes,sizeof(bytes),0xd83d,&state) &&
          written==(size_t)-1 && *error()==EILSEQ && bytes[0]=='A',89);
    CHECK(select_locale(LC_ALL,"C"),87);
}

static void check_collation(void)
{
    HMODULE crt=GetModuleHandleW(L"ucrtbase.dll");
    void *(__cdecl *create)(int,const char *)=(void *)GetProcAddress(crt,"_create_locale");
    void (__cdecl *release)(void *)=(void *)GetProcAddress(crt,"_free_locale");
    int (__cdecl *compare)(const char *,const char *,void *)=(void *)GetProcAddress(crt,"_strcoll_l");
    int (__cdecl *wide_compare)(const WCHAR *,const WCHAR *,void *)=(void *)GetProcAddress(crt,"_wcscoll_l");
    size_t (__cdecl *transform)(char *,const char *,size_t,void *)=(void *)GetProcAddress(crt,"_strxfrm_l");
    size_t (__cdecl *wide_transform)(WCHAR *,const WCHAR *,size_t,void *)=(void *)GetProcAddress(crt,"_wcsxfrm_l");
    size_t (__cdecl *format)(char *,size_t,const char *,const struct tm *,void *)=(void *)GetProcAddress(crt,"_strftime_l");
    int *(__cdecl *error)(void)=(void *)GetProcAddress(crt,"_errno");
    CHECK(create && release && compare && wide_compare && transform && wide_transform && format && error,90);
    void *c=create(LC_ALL,"C"), *utf8=create(LC_ALL,"en-US.UTF-8");
    CHECK(c && utf8 && compare("abc","ABC",c)>0 && wide_compare(L"abc",L"ABC",c)>0,91);
    char key[80];
    WCHAR wide[80];
    CHECK(transform(NULL,"xy",0,c)==2 && transform(key,"xy",1,c)==2 && *key=='x',92);
    CHECK(wide_transform(wide,L"xy",4,c)==2 && wide[1]=='y' && !wide[2],93);
    const char word[]="A\xed\x95\x9c";
    size_t n=transform(NULL,word,0,utf8);
    CHECK(n>0 && n<80 && wide_transform(NULL,L"A한",0,utf8)==n,94);
    CHECK(transform(key,word,sizeof(key),utf8)==n && wide_transform(wide,L"A한",80,utf8)==n,95);
    for (size_t j=0;j<=n;++j) CHECK((BYTE)key[j]==wide[j],96);
    CHECK(!key[n] && !compare(word,word,utf8) && compare("a","b",utf8)<0,97);
    CHECK(transform(key,word,n,utf8)==n && !*key && *error()==ERANGE,99);
    *error()=0;
    CHECK(wide_transform(wide,L"A한",n,utf8)==n && !*wide && *error()==ERANGE,100);
    struct tm date={.tm_year=126,.tm_mon=11,.tm_mday=20};
    CHECK(format(key,sizeof(key),"%Y-%m-%d",&date,utf8)==10 && key[3]=='6' && key[5]=='1' &&
          key[6]=='2' && key[8]=='2' && key[9]=='0' && !key[10],98);
    release(utf8);
    release(c);
}

void start(void)
{
    const WCHAR hex[]=L" 0xffffffffffffffff!";
    const WCHAR negative[]=L"-2";
    const WCHAR invalid[]=L" xyz";
    WCHAR *end=NULL;
    CHECK(_wcstoui64(hex,&end,0)==~0ull && end==hex+19 && *end==L'!',10);
    CHECK(_wcstoui64(negative,&end,10)==~1ull && end==negative+2 && !*end,11);
    CHECK(!_wcstoui64(invalid,&end,10) && end==invalid,12);
    check_wide_ctype();
    check_multibyte();
    check_collation();
    ExitProcess(42);
}
