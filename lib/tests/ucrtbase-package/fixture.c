#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <time.h>
#include <math.h>
#include <stdlib.h>
#include <wchar.h>
#include <errno.h>
#undef iswalnum
#undef iswxdigit
#undef iswascii
#undef iswcntrl
#undef iswpunct
#undef toupper
#define CHECK(x, n) do { if (!(x)) ExitProcess(n); } while (0)
__declspec(dllimport) int __cdecl isalnum(int),isupper(int),islower(int),iswalnum(WCHAR),iswxdigit(WCHAR),iswascii(WCHAR),iswcntrl(WCHAR),iswpunct(WCHAR);
__declspec(dllimport) char *__cdecl setlocale(int,const char *);
__declspec(dllimport) int __cdecl ___mb_cur_max_func(void),___lc_collate_cp_func(void);
__declspec(dllimport) const WORD *__cdecl __pctype_func(void);
__declspec(dllimport) WCHAR **__cdecl ___lc_locale_name_func(void);
__declspec(dllimport) void __cdecl _lock_locales(void),_unlock_locales(void);


__declspec(dllimport) int *__cdecl _errno(void);
__declspec(dllimport) int __cdecl toupper(int);
__declspec(dllimport) int __cdecl __stdio_common_vsprintf_s(UINT64,char *,size_t,const char *,void *,va_list);
__declspec(dllimport) int __cdecl rand_s(unsigned *);
__declspec(dllimport) WCHAR *__cdecl _wgetcwd(WCHAR *,int);
__declspec(dllimport) void __cdecl _invoke_watson(const WCHAR *,const WCHAR *,const WCHAR *,UINT,ULONG_PTR);
__declspec(dllimport) void *__cdecl _o_calloc(size_t,size_t),*_o__calloc_base(size_t,size_t);
__declspec(dllimport) void *__cdecl _o__realloc_base(void *,size_t);
__declspec(dllimport) void __cdecl _o__free_base(void *);
__declspec(dllimport) int __cdecl __uncaught_exceptions(void);
__declspec(dllimport) void *__cdecl __AdjustPointer(void *,const int *);
__declspec(dllimport) int __cdecl _o_atoi(const char *);
__declspec(dllimport) long __cdecl _o_strtol(const char *,char **,int);
__declspec(dllimport) short __cdecl _o__dsign(double);
__declspec(dllimport) void *__cdecl _o_realloc(void *,size_t);
__declspec(dllimport) double __cdecl _o_pow(double,double);
__declspec(dllimport) double __cdecl _o_acos(double),_o_ceil(double),_o_cos(double),_o_exp(double);
__declspec(dllimport) double __cdecl _o_floor(double),_o_fmod(double,double),_o_modf(double,double *);
__declspec(dllimport) double __cdecl _o_sin(double),_o_tan(double);
__declspec(dllimport) double __cdecl _o_cosh(double),_o_exp2(double),_o_fabs(double);
__declspec(dllimport) double __cdecl _o_log10(double),_o_log2(double),_o_sinh(double),_o_tanh(double);
__declspec(dllimport) int __cdecl _o_isprint(int),_o__fpclass(double);
__declspec(dllimport) int __cdecl _o__splitpath_s(const char *,char *,size_t,char *,size_t,char *,size_t,char *,size_t);
__declspec(dllimport) int __cdecl _o_mbstowcs_s(size_t *,wchar_t *,size_t,const char *,size_t);
__declspec(dllimport) float __cdecl _o_floorf(float),_o_powf(float,float),_o_roundf(float),_o_sqrtf(float);
__declspec(dllimport) int __cdecl _o_strcpy_s(char *,size_t,const char *);
__declspec(dllimport) float __cdecl _o_log10f(float);
__declspec(dllimport) int *__cdecl __sys_nerr(void);
__declspec(dllimport) _invalid_parameter_handler __cdecl
    _set_thread_local_invalid_parameter_handler(_invalid_parameter_handler);
typedef int (__cdecl *scan_w_fn)(UINT64,const WCHAR *,size_t,const WCHAR *,_locale_t,va_list);
__declspec(dllimport) int __cdecl _o___stdio_common_vswscanf(UINT64,const WCHAR *,size_t,const WCHAR *,_locale_t,va_list);
__declspec(dllimport) int __cdecl _o___stdio_common_vsscanf(UINT64,const char *,size_t,const char *,_locale_t,va_list);
__declspec(dllimport) void __cdecl _o_qsort(void *,size_t,size_t,int (__cdecl *)(const void *,const void *));
__declspec(dllimport) void __cdecl qsort_s(void *,size_t,size_t,int (__cdecl *)(void *,const void *,const void *),void *);
__declspec(dllimport) WCHAR *__cdecl _W_Getdays(void);
__declspec(dllimport) char *__cdecl _Getmonths(void);
__declspec(dllimport) void *__cdecl _Gettnames(void);
__declspec(dllimport) size_t __cdecl _Strftime(char *,size_t,const char *,const struct tm *,void *);
__declspec(dllimport) size_t __cdecl _Wcsftime(WCHAR *,size_t,const WCHAR *,const struct tm *,void *);
static int format(char *buf,size_t length,const char *pattern,...)
{
    va_list arg;
    va_start(arg,pattern);
    int result=__stdio_common_vsprintf_s(0,buf,length,pattern,NULL,arg);
    va_end(arg);
    return result;
}

static int format_wide_secure(WCHAR *buffer,size_t count,const WCHAR *format,...)
{
    va_list args;
    va_start(args,format);
    int result=__stdio_common_vswprintf_s(0,buffer,count,format,NULL,args);
    va_end(args);
    return result;
}

static void test_framework_crt(void)
{
    CHECK(!_set_errno(EDOM) && *_errno()==EDOM,109);
    CHECK(toupper('z')=='Z' && toupper('Z')=='Z' && toupper(0xe9)==0xe9,110);
    WCHAR padded[5]={1,1,1,1,1};
    CHECK(wcsncpy(padded,L"\u03b2",4)==padded && padded[0]==0x03b2 && !padded[1] && !padded[3] && padded[4]==1,111);
    WCHAR output[9];
    CHECK(format_wide_secure(output,9,L"%ls:%d",L"\u03b2",21)==4 &&
        output[0]==0x03b2 && output[3]=='1' && !output[4],112);
    output[3]='x';
    CHECK(format_wide_secure(output,3,L"four")==-1 && !output[0] && output[3]=='x',113);
}
static int compare(const void *a,const void *b)
{
    return *(const int *)a-*(const int *)b;
}

static int compare_with_direction(void *context,const void *a,const void *b)
{
    return *(const int *)context*compare(a,b);
}

static void test_icu_crt(void)
{
    char *end,text[9]="=";
    CHECK(_o_atoi(" -21x")==-21 && _o_strtol("  -0x2fg",&end,0)==-47 && *end=='g',80);
    CHECK(strtoul("4294967296!",&end,10)==0xffffffffUL && *end=='!' && *_errno()==34,81);
    CHECK(strncpy(text+1,"baab",6)==text+1 && text[6]==0 && strrchr(text,'b')==text+4 &&
        strcat(text,"z")==text && text[5]=='z' && !text[6],82);
    WCHAR *last;
    CHECK(wcstod(L" -0x1.8p2x",&last)==-6.0 && *last=='x' &&
        wcstof(L" 2.5y",&last)==2.5f && *last=='y',83);
    CHECK(wcstoul(L"4294967296x",&last,10)==0xffffffffUL && *last=='x' && *_errno()==34 &&
        wcstoull(L"0x100000000z",&last,0)==0x100000000ULL && *last=='z',84);
    int values[]={3,1,2};
    _o_qsort(values,3,sizeof(int),compare);
    CHECK(values[0]==1 && values[1]==2 && values[2]==3 && _o__dsign(-0.0)!=0 && !_o__dsign(0.0),85);
    int descending=-1;
    qsort_s(values,3,sizeof(int),compare_with_direction,&descending);
    CHECK(values[0]==3 && values[1]==2 && values[2]==1,160);
    char *memory=_o_realloc(NULL,8);
    CHECK(memory,86);
    memory[0]='A';
    memory=_o_realloc(memory,16);
    CHECK(memory && memory[0]=='A',87);
    _o__free_base(memory);
}

static void test_icu_math(void)
{
    CHECK(cosh(-1.0)>1.543 && cosh(-1.0)<1.544,161);
    CHECK(tanh(-1.0)<-0.761 && tanh(-1.0)>-0.762,162);
    CHECK(_copysign(2.0,-0.0)==-2.0 && _copysign(-2.0,0.0)==2.0,163);
    double integral;
    CHECK(modf(-2.5,&integral)==-0.5 && integral==-2.0 && round(-2.5)==-3.0,88);
    CHECK(pow(1.5,3.0)==3.375 && _o_pow(2.0,-3.0)==0.125 && sqrt(144.0)==12.0,89);
    double whole_part;
    char copied[4];
    CHECK(_o_acos(1)==0 && _o_ceil(-1.25)==-1 && _o_cos(0)==1 && _o_exp(0)==1 &&
        _o_floor(-1.25)==-2 && _o_floorf(1.25f)==1 && _o_fmod(7,2)==1 &&
        _o_modf(2.5,&whole_part)==0.5 && whole_part==2 && _o_powf(2,3)==8 &&
        _o_roundf(-1.5f)==-2 && _o_sin(0)==0 && _o_sqrtf(16)==4 && _o_tan(0)==0 &&
        !_o_strcpy_s(copied,sizeof(copied),"abc") && copied[2]=='c' && !copied[3],138);
    CHECK(acos(1.0)==0.0 && asin(0.0)==0.0 && atan(0.0)==0.0 &&
        atan2(1.0,1.0)>0.785 && atan2(1.0,1.0)<0.786,90);
    CHECK(tanhf(1.0f)>0.761f && tanhf(1.0f)<0.762f && tanhf(-1.0f)<-0.761f,91);
    *_errno()=0;
    CHECK(isnan(asin(2.0)) && *_errno()==EDOM,92);
}

static void test_icu_text_environment(void)
{
    CHECK(SetEnvironmentVariableW(L"Execute_Icu",L"present"),93);
    const char *value=getenv("execute_icu");
    CHECK(value && value[0]=='p' && value[6]=='t' && !value[7] && !getenv("missing_Execute_Icu"),94);
    CHECK(__sys_nerr() && *__sys_nerr()>=ERANGE && strerror(ENOENT)[0]=='N',95);
    char buffer[4];
    CHECK(!strerror_s(buffer,sizeof(buffer),-1) && buffer[0]=='U' && !buffer[3],96);
    mbstate_t state={0};
    WCHAR wide;
    CHECK(mbrtowc(&wide,"A",1,&state)==1 && wide=='A' && wcrtomb(buffer,L'B',&state)==1 && buffer[0]=='B',97);
    CHECK(wcrtomb(buffer,0x03b2,&state)==(size_t)-1 && *_errno()==EILSEQ,98);
    div_t parts=div(-17,5);
    CHECK(parts.quot==-3 && parts.rem==-2,99);
}

static int scan_wide(scan_w_fn scan,UINT64 options,const WCHAR *input,size_t limit,const WCHAR *format,...)
{
    va_list args;
    va_start(args,format);
    int result=scan(options,input,limit,format,NULL,args);
    va_end(args);
    return result;
}

static int scan_narrow(const char *input,size_t limit,const char *format,...)
{
    va_list args;
    va_start(args,format);
    int result=_o___stdio_common_vsscanf(0,input,limit,format,NULL,args);
    va_end(args);
    return result;
}

static unsigned invalid_count;
static void invalid_scan(const WCHAR *expression,const WCHAR *function,const WCHAR *file,unsigned line,uintptr_t reserved)
{
    ++invalid_count;
}

static void test_scans(void)
{
    const WCHAR bounded[]={'4','2',' ','a','b','c','x'};
    WCHAR wide[5]={0};
    int number=0;
    CHECK(scan_wide(__stdio_common_vswscanf,2,bounded,6,L"%d %[a-z]",&number,wide)==2 &&
        number==42 && wide[0]=='a' && wide[2]=='c' && !wide[3],100);
    char narrow[6]={0};
    CHECK(scan_wide(__stdio_common_vswscanf,0,L"AB",2,L"%[AB]",narrow)==1 &&
        narrow[0]=='A' && narrow[1]=='B' && !narrow[2],101);
    CHECK(scan_wide(__stdio_common_vswscanf,0,L"AB",2,L"%s",narrow)==1 &&
        narrow[0]=='A' && narrow[1]=='B' && !narrow[2],102);
    CHECK(scan_wide(__stdio_common_vswscanf,2,L"\u03b2\u6f22",2,L"%s",wide)==1 &&
        wide[0]==0x03b2 && wide[1]==0x6f22 && !wide[2],103);
    wide[0]='x'; wide[1]='x';
    CHECK(scan_wide(_o___stdio_common_vswscanf,3,L"AB",2,L"%s",wide,1)==0 && !wide[0] && wide[1]=='x',104);
    wide[0]='x';
    _invalid_parameter_handler previous=_set_thread_local_invalid_parameter_handler(invalid_scan);
    CHECK(scan_wide(_o___stdio_common_vswscanf,3,L"AB",2,L"%s",wide,0)==0 &&
        wide[0]=='x' && invalid_count==1 && *_errno()==EINVAL,105);
    _set_thread_local_invalid_parameter_handler(previous);
    const WCHAR fixed[]={'2','.','5','0','x'};
    double decimal;
    CHECK(scan_wide(__stdio_common_vswscanf,0,fixed,3,L"%lf",&decimal)==1 && decimal==2.5,106);
    const char bytes[]={'a','b',' ','1','2','x'};
    CHECK(scan_narrow(bytes,5,"%[a-z] %d",narrow,&number)==2 && !narrow[2] && number==12,107);
    CHECK(scan_narrow("7",1,"%d%",&number)==1 && number==7 && scan_narrow("A",1,"%[",narrow)==0,108);
}

static void test_xaml_crt(void)
{
    CHECK(towlower(L'Z')=='z' && towlower(0x00c9)==0x00c9 &&
        !_wcsnicmp(L"AbCd",L"aBX",2) && _wcsnicmp(L"AbCd",L"aBX",3)<0,114);
    WCHAR drive[3],directory[14],stem[10],ext[8];
    CHECK(!_wsplitpath_s(L"C:\\Folder\\View.xaml",drive,3,directory,14,stem,10,ext,8) &&
        drive[0]=='C' && drive[1]==':' && directory[0]=='\\' && directory[7]=='\\' &&
        stem[0]=='V' && !stem[4] && ext[0]=='.' && ext[1]=='x',115);
    CHECK(_wsplitpath_s(L"C:\\Folder\\View.xaml",drive,3,directory,14,stem,1,ext,8)==ERANGE &&
        !drive[0] && !directory[0] && !stem[0] && !ext[0],116);
    WCHAR number[20],*end;
    CHECK(!_itow_s(INT_MIN,number,20,10) && number[0]=='-' && number[10]=='8' && !number[11],117);
    CHECK(!_ultow_s(0xffffffffUL,number,20,16) && number[0]=='f' && number[7]=='f' && !number[8],118);
    CHECK(_wtoi(L" -421end")==-421 && _wcstoi64(L"0x100000000x",&end,0)==0x100000000LL && *end=='x',119);
    char *data=_recalloc(NULL,4,1);
    CHECK(data && !data[0] && !data[3],120);
    data[3]='Z';
    CHECK(!_recalloc(data,(size_t)-1,2) && *_errno()==ENOMEM && data[3]=='Z',121);
    data=_recalloc(data,65,1);
    CHECK(data && data[3]=='Z' && !data[4] && !data[64],122);
    _o__free_base(data);
}

static void test_xaml_math(void)
{
    CHECK(lroundf(-2.5f)==-3 && lroundf(0x1p31f)==0 && *_errno()==EDOM && roundf(1.5f)==2.0f,123);
    CHECK(_finite(0.5) && !_finite(INFINITY) && !_isnan(INFINITY) && _isnan(NAN),124);
    CHECK(sin(0.5)>0.479 && sin(0.5)<0.480 && sinf(0.5f)>0.479f && sinf(0.5f)<0.480f,125);
    CHECK(cos(0.5)>0.877 && cos(0.5)<0.878 && cosf(0.5f)>0.877f && cosf(0.5f)<0.878f,126);
    CHECK(tanf(0.5f)>0.546f && tanf(0.5f)<0.547f && atan2f(1,1)>0.785f && atan2f(1,1)<0.786f,127);
    CHECK(floor(-1.5)==-2 && ceil(-1.5)==-1 && powf(2.0f,-3.0f)==0.125f && sqrtf(81)==9,128);
    CHECK(exp(1)>2.718 && exp(1)<2.719 && _o_log10f(100.0f)==2.0f,129);
    CHECK(log10(1000)==3 && log2(32)==5,159);
    CHECK(_o_exp2(-3)==0.125 && _o_fabs(-1.5)==1.5 && _o_log10(1000)==3 &&
        _o_log2(32)==5 && _o_cosh(0)==1 && _o_sinh(0)==0 && _o_tanh(0)==0,139);
    CHECK(_o_cosh(1)>1.543 && _o_cosh(1)<1.544 && _o_sinh(-1)<-1.175 && _o_sinh(-1)>-1.176 &&
        _o_tanh(1)>0.761 && _o_tanh(1)<0.762,140);
    CHECK(_o_isprint(' ') && _o_isprint('!') && !_o_isprint('\t') && !_o_isprint(0xe9) &&
        _o__fpclass(-0.0)==0x20 && _o__fpclass(0.0)==0x40 && _o__fpclass(-1.0)==8 &&
        _o__fpclass(1.0)==0x100,141);
    char drive[4], directory[8], name[8], extension[6];
    CHECK(!_o__splitpath_s("D:\\dir\\test.txt",drive,sizeof(drive),directory,sizeof(directory),
        name,sizeof(name),extension,sizeof(extension)) && drive[0]=='D' && drive[1]==':' && !drive[2] &&
        directory[4]=='\\' && !directory[5] && name[3]=='t' && !name[4] && extension[3]=='t' && !extension[4],142);
    CHECK(_o__splitpath_s("D:\\dir\\test.txt",drive,1,directory,sizeof(directory),
        name,sizeof(name),extension,sizeof(extension))==34 && !drive[0] && !directory[0] && !name[0] && !extension[0],143);
    wchar_t converted[4];
    size_t converted_count=0;
    CHECK(!_o_mbstowcs_s(&converted_count,NULL,0,"\xe9!",2) && converted_count==3 &&
        !_o_mbstowcs_s(&converted_count,converted,4,"\xe9!",2) &&
        converted_count==3 && converted[0]==0xe9 && converted[1]==L'!' && !converted[2],144);
    CHECK(_o_mbstowcs_s(&converted_count,converted,2,"abc",(size_t)-1)==80 &&
        converted_count==2 && converted[0]==L'a' && !converted[1],145);
}

#include <setjmp.h>
__declspec(dllimport) int __cdecl __attribute__((returns_twice)) __intrinsic_setjmp(jmp_buf,void *);

static __attribute__((noinline)) void check_longjmp(int unwind)
{
    jmp_buf buffer;
    volatile int reached=0;
    int code=__intrinsic_setjmp(buffer,unwind ? __builtin_frame_address(0) : NULL);
    if (!code) {
        reached=1;
        longjmp(buffer,unwind ? 19 : 0);
    }
    CHECK(reached==1 && code==(unwind ? 19 : 1),146+unwind);
}

__declspec(dllimport) struct tm *__cdecl _o__localtime64(const __time64_t *);
__declspec(dllimport) unsigned long long __cdecl _o__strtoui64(const char *,char **,int);
__declspec(dllimport) size_t __cdecl _o_wcsftime(wchar_t *,size_t,const wchar_t *,const struct tm *);
__declspec(dllimport) int __cdecl _o_wcstombs_s(size_t *,char *,size_t,const wchar_t *,size_t);

static void check_localtime(int timezone)
{
    if (timezone) CHECK(SetEnvironmentVariableW(L"TZ",L"PST8PDT"),148);
    _tzset();
    const __time64_t summer=1719792000, winter=1704067200, invalid=-1;
    struct tm *date=_o__localtime64(&summer);
    CHECK(date && date->tm_hour==(timezone ? 17 : 0) && date->tm_isdst==timezone,152);
    CHECK(date->tm_year==124 && date->tm_mon==(timezone ? 5 : 6) &&
        date->tm_mday==(timezone ? 30 : 1) && date->tm_min==0,149);
    WCHAR formatted[12];
    CHECK(_o_wcsftime(formatted,12,L"%Y-%m-%d",date)==10 &&
          formatted[5]==L'0' && formatted[6]==(timezone ? L'6' : L'7') && !formatted[10],153);
    CHECK(_o__localtime64(&winter)==date && date->tm_year==(timezone ? 123 : 124) &&
        date->tm_mon==(timezone ? 11 : 0) && date->tm_hour==(timezone ? 16 : 0) && !date->tm_isdst,150);
    struct tm bad;
    CHECK(_localtime64_s(&bad,&invalid)==22 && *_errno()==22 && bad.tm_sec==-1 &&
        bad.tm_year==-1 && bad.tm_isdst==-1,151);
}

static void check_dxgi_crt(void)
{
    char *end;
    CHECK(_o__strtoui64("0x1234q",&end,0)==0x1234 && *end=='q',154);
    *_errno()=0;
    CHECK(_o__strtoui64("18446744073709551616",&end,10)==~0ull && !*end && *_errno()==34,155);
    char text[4];
    size_t count=0;
    CHECK(!_o_wcstombs_s(&count,text,sizeof(text),L"\x00e9!",3) &&
          count==3 && (unsigned char)text[0]==0xe9 && text[1]=='!' && !text[2],156);
    CHECK(_o_wcstombs_s(&count,text,sizeof(text),L"\x0400",3)==EILSEQ && !count && !text[0],157);
    CHECK(_o_wcstombs_s(&count,text,2,L"abc",(size_t)-1)==80 && count==2 && text[0]=='a' && !text[1],158);
}

void WINAPI start(void)
{
    if (GetCommandLineW()[0]=='W') {
        _invoke_watson(NULL,NULL,NULL,0,0);
        ExitProcess(61);
    }
    if (GetCommandLineW()[0]=='T') {
        check_localtime(1);
        ExitProcess(42);
    }
    test_icu_crt();
    test_icu_math();
    test_icu_text_environment();
    test_scans();
    test_framework_crt();
    test_xaml_crt();
    test_xaml_math();
    check_longjmp(0);
    check_longjmp(1);
    check_localtime(0);
    check_dxgi_crt();
    CHECK(isalnum('a') && isalnum('7') && !isalnum('.') && !isalnum(0xe9),10);
    CHECK(isupper('A') && !isupper('a') && islower('a') && !islower('A'),11);
    WCHAR lower_test[]=L"Ab!";
    CHECK(!_wcslwr_s(lower_test,4) && lower_test[0]=='a' && lower_test[2]=='!',12);
    CHECK(iswascii(127) && !iswascii(128) && iswcntrl(9) && !iswcntrl('a') && iswpunct('!') && !iswpunct('9'),12);
    CHECK(iswalnum(0xe9) && iswxdigit('B') && !iswxdigit('Y'),12);
    CHECK(setlocale(0,NULL)[0]=='C' && setlocale(0,"C")[0]=='C' && !setlocale(0,"fr-FR"),13);
    _lock_locales();
    CHECK(___mb_cur_max_func()==1 && !___lc_collate_cp_func() &&
         ___lc_locale_name_func() && !___lc_locale_name_func()[1] &&
         (__pctype_func()['A']&1),14);
    CHECK(setlocale(0,"en-US.UTF8") && ___mb_cur_max_func()==4 &&
          ___lc_collate_cp_func()==65001 && ___lc_locale_name_func()[1] &&
          ___lc_locale_name_func()[1][0]=='e',201);
    CHECK(!setlocale(0,"not-a-locale") && setlocale(0,NULL)[0]=='e',202);
    CHECK(setlocale(0,"C") && ___mb_cur_max_func()==1 && !___lc_locale_name_func()[1],203);
    _unlock_locales();
    CHECK(btowc(-1)==0xffff && btowc(0xe9)==0xe9,15);
    char *end;
    const float value=strtof("2.5x",&end);
    CHECK(value==2.5f && *end=='x',16);
    CHECK(atol("-18X")==-18 && atol("2147483648")==2147483647 && *_errno()==34,17);
    char text[12];
    CHECK(format(text,sizeof(text),"%s:%d","go",42)==5 && text[0]=='g' && text[4]=='2' && !text[5],18);
    CHECK(format(text,3,"%s","long")==-1 && !text[0],19);
    unsigned first=0,second=0;
    CHECK(!rand_s(&first) && !rand_s(&second) && first!=second && rand_s(NULL)==22,20);
    WCHAR cwd[MAX_PATH];
    CHECK(_wgetcwd(cwd,MAX_PATH)==cwd && cwd[0]=='C' && cwd[1]==':',21);
    WCHAR *days=_W_Getdays();
    char *months=_Getmonths();
    void *calendar=_Gettnames();
    CHECK(days && days[0]==':' && days[1]=='S' && months && months[1]=='J' && calendar,22);
    struct tm leap={.tm_year=124,.tm_mon=1,.tm_mday=29,.tm_wday=4,.tm_yday=59};
    WCHAR date[24];
    char date_a[24];
    CHECK(_Wcsftime(date,24,L"%Y-%m-%d %a",&leap,calendar)==14 && date[0]=='2' &&
        date[10]==' ' && date[11]=='T',23);
    CHECK(_Strftime(date_a,24,"%Y-%m-%d",&leap,calendar)==10 && date_a[9]=='9',24);
    CHECK(!_Wcsftime(date,24,L"%Z",&leap,calendar) && !date[0],25);
    const double log2=log(2.0);
    const float log2f=logf(2.0f);
    CHECK(log2>0.69314718 && log2<0.69314719 && log2f>0.693147f && log2f<0.693148f,26);
    BYTE *first_allocation=_o_calloc(2,4), *second_allocation=_o__calloc_base(4,8);
    CHECK(first_allocation && second_allocation && !first_allocation[7] && !second_allocation[31],27);
    CHECK(!_o__calloc_base(SIZE_MAX,2),28);
    first_allocation[0]=42;
    first_allocation=_o__realloc_base(first_allocation,16);
    CHECK(first_allocation && first_allocation[0]==42,29);
    int offsets[]={3,-1,0};
    CHECK(__AdjustPointer(first_allocation,offsets)==first_allocation+3 && !__uncaught_exceptions(),30);
    _o__free_base(first_allocation);
    _o__free_base(second_allocation);
    ExitProcess(42);
}
