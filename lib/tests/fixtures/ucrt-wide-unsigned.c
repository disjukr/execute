#include <windows.h>
#include <locale.h>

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
    ExitProcess(42);
}
