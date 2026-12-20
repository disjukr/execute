#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <locale.h>
#include <stdarg.h>
/* Clang's freestanding float.h has no Microsoft CRT extensions. */
__declspec(dllimport) unsigned int __cdecl _controlfp(unsigned int,unsigned int);
__declspec(dllimport) int __cdecl _finite(double);
__declspec(dllimport) int __cdecl _fpclass(double);
enum { _MCW_RC=0x300,_MCW_PC=0x30000,_RC_DOWN=0x100,_PC_24=0x20000,_FPCLASS_NZ=0x20 };
#include <errno.h>
typedef void (__cdecl *init_fn)(void);
__declspec(dllimport) void __cdecl _initterm(init_fn *,init_fn *);
__declspec(dllimport) _onexit_t __cdecl __dllonexit(_onexit_t,_onexit_t **,_onexit_t **);
__declspec(dllimport) int _adjust_fdiv;

__declspec(dllimport) float __cdecl floorf(float);
__declspec(dllimport) float __cdecl powf(float,float);
__declspec(dllimport) wchar_t * __cdecl wcstok_s(wchar_t *,const wchar_t *,wchar_t **);
static int __cdecl compare_int(const void *a,const void *b)
{
    return *(const int *)a-*(const int *)b;
}
static int order;
static void __cdecl first(void) { order=4; }
static void __cdecl second(void) { order=order*10+2; }
static int __cdecl finish(void) { return order; }

static void check_type_info(HMODULE crt)
{
    void (__cdecl *destroy)(SLIST_HEADER *)=(void *)GetProcAddress(crt,"_o___std_type_info_destroy_list");
    int (__cdecl *compare)(const void *,const void *)=(void *)GetProcAddress(crt,"__std_type_info_compare");
    size_t (__cdecl *hash)(const void *)=(void *)GetProcAddress(crt,"__std_type_info_hash");
    struct { char *name; char mangled[4]; } a={NULL,".A"},b={NULL,".B"};
    if (!destroy || (FARPROC)destroy!=GetProcAddress(crt,"__std_type_info_destroy_list") ||
        !compare || !hash || compare(&a,&a) || compare(&a,&b)>=0 ||
        hash(&a)!=(0x811c9dc5u^'A')*0x1000193u) ExitProcess(94);
    SLIST_HEADER list;
    InitializeSListHead(&list);
    for (int i=0;i<2;i++) {
        SLIST_ENTRY *entry=malloc(sizeof(*entry));
        if (!entry) ExitProcess(95);
        InterlockedPushEntrySList(&list,entry);
    }
    if (QueryDepthSList(&list)!=2) ExitProcess(96);
    destroy(&list);
    if (QueryDepthSList(&list) || InterlockedPopEntrySList(&list)) ExitProcess(97);
    destroy(&list);
}

static void check_onexit(HMODULE crt)
{
    struct { init_fn *first,*last,*end; DWORD guard; } table={NULL,NULL,NULL,42};
    int (__cdecl *init)(void *)=(void *)GetProcAddress(crt,"_o__initialize_onexit_table");
    int (__cdecl *add)(void *,init_fn)=(void *)GetProcAddress(crt,"_o__register_onexit_function");
    int (__cdecl *run)(void *)=(void *)GetProcAddress(crt,"_o__execute_onexit_table");
    int (__cdecl *register_exit)(init_fn)=(void *)GetProcAddress(crt,"_o__crt_atexit");
    void (__cdecl *flush)(void)=(void *)GetProcAddress(crt,"_o__cexit");
    if (!init || !add || !run || !register_exit || !flush || init(NULL)!=-1 ||
        init(&table) || add(&table,second) || add(&table,first) || run(&table) ||
        order!=42 || table.first || table.last || table.end || table.guard!=42) ExitProcess(87);
    order=0;
    if (run(&table) || order || register_exit(second) || register_exit(first)) ExitProcess(88);
    flush();
    if (order!=42) ExitProcess(89);
    order=0;
    flush();
    if (order) ExitProcess(90);
}

__declspec(dllimport) __attribute__((returns_twice)) int __cdecl _setjmp3(DWORD *,int,...);
__declspec(dllimport) __declspec(noreturn) void __cdecl longjmp(DWORD *,int);
static volatile int unwound;
static EXCEPTION_DISPOSITION WINAPI cleanup(EXCEPTION_RECORD *rec,void *frame,CONTEXT *context,void *dispatch)
{
    if (!(rec->ExceptionFlags&EXCEPTION_UNWINDING)) ExitProcess(15);
    ++unwound;
    return ExceptionContinueSearch;
}
static void check_jump(int value)
{
    struct { DWORD state[16],end; } frame;
    frame.end=0x12345678;
    int result=_setjmp3(frame.state,0);
    if (!result) {
        EXCEPTION_REGISTRATION_RECORD inner={(void *)__readfsdword(0),cleanup};
        __writefsdword(0,(DWORD)&inner);
        longjmp(frame.state,value);
    }
    if (__readfsdword(0)!=frame.state[6] || unwound!=1) ExitProcess(16);
    unwound=0;
    if (result!=(value ? value : 1) || frame.end!=0x12345678 || frame.state[8]!=0x56433230) ExitProcess(14);
}

static int format(HMODULE crt,WCHAR *text,SIZE_T capacity,const WCHAR *pattern,...)
{
    int (__cdecl *print)(ULONGLONG,WCHAR *,SIZE_T,const WCHAR *,void *,va_list)=
        (void *)GetProcAddress(crt,"_o___stdio_common_vswprintf");
    if (!print) ExitProcess(92);
    va_list args;
    va_start(args,pattern);
    int count=print(0,text,capacity,pattern,NULL,args);
    va_end(args);
    return count;
}

static int invalid_count;
static void __cdecl invalid_argument(const WCHAR *expr,const WCHAR *func,const WCHAR *file,
                                     unsigned int line,uintptr_t reserved)
{
    ++invalid_count;
}

static void check_checked_crt(HMODULE crt)
{
    void (__cdecl *lock)(int)=(void *)GetProcAddress(crt,"_lock");
    void (__cdecl *unlock)(int)=(void *)GetProcAddress(crt,"_unlock");
    int (__cdecl *copy)(void *,size_t,const void *,size_t)=(void *)GetProcAddress(crt,"memcpy_s");
    int (__cdecl *move)(void *,size_t,const void *,size_t)=(void *)GetProcAddress(crt,"memmove_s");
    int (__cdecl *itow)(int,WCHAR *,size_t,int)=(void *)GetProcAddress(crt,"_itow_s");
    int (__cdecl *wide64)(unsigned long long,WCHAR *,size_t,int)=(void *)GetProcAddress(crt,"_ui64tow_s");
    _invalid_parameter_handler (__cdecl *set)(_invalid_parameter_handler)=
        (void *)GetProcAddress(crt,"_set_thread_local_invalid_parameter_handler");
    if (!lock || !unlock || !copy || !move || !itow || !wide64 || !set) ExitProcess(94);
    lock(9);
    lock(9);
    void *p=malloc(24);
    if (!p) ExitProcess(95);
    free(p);
    unlock(9);
    unlock(9);
    char buffer[]="xxxxx!";
    if (copy(buffer,4,"abcd",4) || move(buffer+1,4,buffer,4) || strcmp(buffer,"aabcd!")) ExitProcess(96);
    _invalid_parameter_handler old=set(invalid_argument);
    if (copy(buffer,4,"abcde",5)!=ERANGE || *_errno()!=ERANGE || invalid_count!=1 ||
        buffer[0] || buffer[1] || buffer[2] || buffer[3] || buffer[4]!='d') ExitProcess(97);
    set(old);
    WCHAR digits[32];
    if (itow(-42,digits,32,10) || lstrcmpW(digits,L"-42") ||
        wide64(0x123456789abcdef0ULL,digits,32,16) || lstrcmpW(digits,L"123456789abcdef0")) ExitProcess(98);
}

void start(void)
{
    HMODULE crt=GetModuleHandleW(L"msvcrt.dll");
    if (!crt || !GetProcAddress(crt,"_purecall") ||
        GetProcAddress(crt,"_o__purecall")!=GetProcAddress(crt,"_purecall")) ExitProcess(85);
    check_type_info(crt);
    check_checked_crt(crt);
    check_onexit(crt);
    WCHAR message[40];
    if (format(crt,message,40,L"%ls:%04X %I64u %.1f",L"abc",42,4294967297ull,1.5)!=23 ||
        lstrcmpW(message,L"abc:002A 4294967297 1.5")) ExitProcess(93);
    int (__cdecl *compare)(const WCHAR *,const WCHAR *,size_t)=(void *)GetProcAddress(crt,"wcsncmp");
    if (!compare || compare(L"abc",L"abd",2) || compare(L"abc",L"abd",3)>=0) ExitProcess(86);
    char *stop;
    if (strtoul("0xDeadBeef!",&stop,0)!=0xdeadbeefUL || *stop!='!' ||
        strtol("-052 ",&stop,0)!=-42 || *stop!=' ') ExitProcess(17);
    *_errno()=0;
    if (strtoul("4294967296",NULL,10)!=0xffffffffUL || *_errno()!=ERANGE) ExitProcess(18);
    init_fn list[]={first,NULL,second};
    _initterm(list,list+3);
    if (_adjust_fdiv || order!=42) ExitProcess(1);
    int (__cdecl *init_e)(_onexit_t *,_onexit_t *)=(void *)GetProcAddress(crt,"_initterm_e");
    _onexit_t checks[]={NULL,finish,NULL};
    if (!init_e || init_e(checks,checks+1) || init_e(checks,checks+3)!=42) ExitProcess(91);
    _onexit_t *begin=calloc(1,sizeof(*begin)),*end=begin;
    if (!begin || *begin || __dllonexit(finish,&begin,&end)!=finish ||
        end!=begin+1 || (*begin)()!=42) ExitProcess(2);
    free(begin);
    char *text=_strdup("abc");
    if (!text) ExitProcess(3);
    text=realloc(text,256);
    if (!text || strcmp(text,"abc")) ExitProcess(4);
    memmove(text+1,text,4);
    if (strcmp(text,"aabc")) ExitProcess(5);
    memset(text+1,42,251);
    if (text[0]!='a' || text[111]!=42 || text[251]!=42) ExitProcess(6);
    free(text);
    if (calloc((size_t)-1,2) || *_errno()!=ENOMEM) ExitProcess(7);
    if (strcmp(setlocale(LC_ALL,NULL),"C") || !setlocale(LC_ALL,".UTF-8") ||
            _stricmp(setlocale(LC_ALL,NULL),"en-US.UTF8") || !setlocale(LC_ALL,"C") ||
            setlocale(-1,"C") || setlocale(LC_ALL,"bogus")) ExitProcess(8);
    if (atoi(" -42")!=-42 || rand()!=41) ExitProcess(9);
    srand(1);
    if (rand()!=41 || rand()!=18467) ExitProcess(10);
    unsigned int old=_controlfp(0,0);
    if ((_controlfp(_RC_DOWN|_PC_24,_MCW_RC|_MCW_PC)&(_MCW_RC|_MCW_PC))!=(_RC_DOWN|_PC_24) ||
        (_controlfp(0,0)&(_MCW_RC|_MCW_PC))!=(_RC_DOWN|_PC_24)) ExitProcess(11);
    _controlfp(old,_MCW_RC|_MCW_PC);
    if (!_finite(0.0) || _fpclass(-0.0)!=_FPCLASS_NZ) ExitProcess(12);
    char *endptr;
    if (atof(" -5.125e+1")!=-51.25 || strtod("0.25;",&endptr)!=0.25 || *endptr!=';')
        ExitProcess(13);
    int values[]={9,7,3,2,8,5,1,4,6,0},key=5;
    qsort(values,10,sizeof(int),compare_int);
    if (values[0] || values[9]!=9 || bsearch(&key,values,10,sizeof(int),compare_int)!=values+5) ExitProcess(17);
    WCHAR *copy=_wcsdup(L"One,Two"),*next=NULL;
    if (!copy || _wcsicmp(copy,L"one,two") || _wcsnicmp(copy,L"ONE",3) || _wcslwr(copy)!=copy ||
        wcscmp(wcstok_s(copy,L",",&next),L"one") || wcscmp(wcstok_s(NULL,L",",&next),L"two"))
        ExitProcess(18);
    free(copy);
    if (!getenv("SystemRoot") || !*getenv("SYSTEMROOT") || getenv("Missing_Env_0x42") ||
        !getenv("windir") || strcmp(getenv("WINDIR"),getenv("SystemRoot")) ||
        !getenv("SYSTEMDRIVE") || strcmp(getenv("SystemDrive"),"C:")) ExitProcess(19);
    if (floorf(-1.25f)!=-2 || powf(2,3)!=8) ExitProcess(20);
    check_jump(0);
    check_jump(42);
    /* The old x87 arctangent reduction recursed between 5/12 and 7/17.
     * Run the actual guest instruction, including the pop of ST(0). */
    double y=5.0,x=12.0,angle;
    __asm__ volatile("fldl %1; fldl %2; fpatan; fstpl %0"
        : "=m"(angle) : "m"(y),"m"(x) : "st","st(1)");
    if (!(angle>0.39479111969 && angle<0.39479111971)) ExitProcess(15);
    ExitProcess(42);
}
