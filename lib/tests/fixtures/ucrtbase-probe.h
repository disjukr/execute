/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include <locale.h>
#include <stdarg.h>

typedef int (*secure_copy)(wchar_t *, size_t, const wchar_t *, size_t);
typedef void *(*calloc_fn)(size_t, size_t);
typedef void *(*realloc_fn)(void *, size_t);
typedef void (*free_fn)(void *);
typedef int *(*errno_fn)(void);
typedef void (*exit_callback)(void);
typedef struct { exit_callback *first, *last, *end; } exit_table;
typedef int (*table_fn)(exit_table *);
typedef int (*register_fn)(exit_table *, exit_callback);
typedef unsigned int *(*commode_fn)(void);
typedef int (*set_mode_fn)(int);
typedef int (*get_mode_fn)(int *);
typedef void (*app_type_fn)(int);
struct math_exception { int type; char *name; double arg1, arg2, retval; };
typedef void (*set_math_handler_fn)(int (*)(struct math_exception *));
typedef double (*scale_fn)(double, int);
typedef int (*ctype_fn)(int);
typedef int (*wctype_fn)(wchar_t);
typedef int (*compare_fn)(const char *, const char *, size_t);
typedef int (*wcompare_fn)(const wchar_t *, const wchar_t *);
typedef double (*strtod_fn)(const char *, char **);
typedef long long (*strtoll_fn)(const char *, char **, int);
typedef unsigned long long (*strtoull_fn)(const char *, char **, int);
typedef long (*wcstol_fn)(const wchar_t *, wchar_t **, int);
typedef long long (*wcstoll_fn)(const wchar_t *, wchar_t **, int);
typedef struct lconv *(*localeconv_fn)(void);
typedef char ***(*argv_fn)(void);
typedef char **(*environment_fn)(void);
typedef char *(*command_tail_fn)(void);
typedef int (*initialize_env_fn)(void);
typedef int (*text_compare_fn)(const char *, const char *);
typedef int (*narrow_format_fn)(uint64_t, char *, size_t, const char *, void *, va_list);
typedef int (*wide_format_fn)(uint64_t, wchar_t *, size_t, const wchar_t *, void *, va_list);

static int exit_sequence;
static void exit_first(void) { exit_sequence = 10 * exit_sequence + 1; }
static void exit_second(void) { exit_sequence = 10 * exit_sequence + 2; }
static int crt_init_first(void) {exit_first(); return 0;}
static int crt_init_error(void) {exit_second(); return 73;}
static int on_math_error(struct math_exception *error)
{
    if (error->type != 3 || error->arg1 != 1.0 || error->arg2 != 1024) return 0;
    error->retval = 57;
    return 1;
}

#define REQUIRE(condition, code) do { if (!(condition)) ExitProcess(100 + (code)); } while (0)

static void check_core_crt_initializers(HMODULE ucrt)
{
    HMODULE kernelbase=GetModuleHandleW(L"kernelbase.dll");
    typedef int (*checked_init)(void);
    void (*init)(exit_callback *,exit_callback *)=(void *)GetProcAddress(kernelbase,"_initterm");
    int (*init_checked)(checked_init *,checked_init *)=(void *)GetProcAddress(kernelbase,"_initterm_e");
    FARPROC purecall=GetProcAddress(kernelbase,"_purecall");
    REQUIRE(init && (FARPROC)init==GetProcAddress(ucrt,"_initterm") &&
            init_checked && (FARPROC)init_checked==GetProcAddress(ucrt,"_initterm_e") &&
            purecall && purecall==GetProcAddress(ucrt,"_purecall"), 565);
    exit_callback normal[]={NULL,exit_first,NULL,exit_second};
    checked_init checked[]={NULL,crt_init_first,crt_init_error,crt_init_first};
    exit_sequence=0;
    init(normal,normal+ARRAYSIZE(normal));
    REQUIRE(exit_sequence==12,566);
    exit_sequence=0;
    REQUIRE(init_checked(checked,checked+ARRAYSIZE(checked))==73 && exit_sequence==12,567);
    exit_sequence=0;
}

static LONG WINAPI unexpected_crt_filter(EXCEPTION_POINTERS *pointers)
{
    (void)pointers;
    return 7;
}

static BOOL has_crt_mode(const WCHAR *command, const WCHAR *option, SIZE_T option_length)
{
    SIZE_T length = 0;
    while (command[length]) length++;
    if (length < option_length) return FALSE;
    const WCHAR *tail = command + length - option_length;
    for (SIZE_T i = 0; i < option_length; i++) if (tail[i] != option[i]) return FALSE;
    return TRUE;
}

static void purecall_callback(void) { ExitProcess(44); }

static void check_stowed_fail_fast(HMODULE kernel)
{
    LPTOP_LEVEL_EXCEPTION_FILTER (WINAPI *set_filter)(LPTOP_LEVEL_EXCEPTION_FILTER) =
        (void *)required(kernel,"SetUnhandledExceptionFilter");
    void (WINAPI *fail_fast)(HRESULT,ULONG,const void *const *) = (void *)required(
        LoadLibraryW(L"combase.dll"),"RoFailFastWithErrorContextInternal2");
    const UINT_PTR frames[]={(UINT_PTR)check_stowed_fail_fast,(UINT_PTR)unexpected_crt_filter};
    const struct {
        DWORD size,signature;
        HRESULT result;
        DWORD form;
        UINT_PTR address;
        ULONG word_size,word_count;
        const UINT_PTR *stack;
        ULONG nested_type;
        const void *nested;
    } record={56,0x53453032,E_INVALIDARG,1,(UINT_PTR)check_stowed_fail_fast,
              sizeof(*frames),ARRAYSIZE(frames),frames,0,NULL};
    const void *entries[]={&record,(const void *)1};
    set_filter(unexpected_crt_filter);
    fail_fast(E_FAIL,ARRAYSIZE(entries),entries);
    ExitProcess(203);
}

static void check_ucrtbase_exception_mode(void)
{
    static const WCHAR purecall_option[] = L" --ucrt-purecall";
    static const WCHAR fail_fast_option[] = L" --ro-fail-fast";
    static const WCHAR stowed_option[] = L" --ro-stowed-fail-fast";
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    WCHAR *(WINAPI *command_line)(void) = (void *)required(kernel, "GetCommandLineW");
    const WCHAR *command = command_line();
    if (has_crt_mode(command,stowed_option,ARRAYSIZE(stowed_option)-1))
        check_stowed_fail_fast(kernel);
    if (has_crt_mode(command, fail_fast_option, ARRAYSIZE(fail_fast_option) - 1)) {
        LPTOP_LEVEL_EXCEPTION_FILTER (WINAPI *set_filter)(LPTOP_LEVEL_EXCEPTION_FILTER) =
            (void *)required(kernel, "SetUnhandledExceptionFilter");
        void (WINAPI *fail_fast)(HRESULT) = (void *)required(
            LoadLibraryW(L"combase.dll"), "RoFailFastWithErrorContext");
        set_filter(unexpected_crt_filter);
        fail_fast(E_FAIL);
        ExitProcess(202);
    }
    if (has_crt_mode(command, purecall_option, ARRAYSIZE(purecall_option) - 1)) {
        HMODULE ucrt = LoadLibraryW(L"ucrtbase.dll");
        typedef void (*handler)(void);
        handler (*set_purecall)(handler) = (void *)required(ucrt, "_set_purecall_handler");
        handler (*get_purecall)(void) = (void *)required(ucrt, "_get_purecall_handler");
        void (*purecall)(void) = (void *)required(ucrt, "_o__purecall");
        REQUIRE(!set_purecall(purecall_callback) && get_purecall() == purecall_callback, 97);
        purecall();
        ExitProcess(198);
    }
}

static int format_narrow(narrow_format_fn fn, char *buffer, size_t size, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int ret = fn(2, buffer, size, format, NULL, args);
    va_end(args);
    return ret;
}

static int format_wide(wide_format_fn fn, wchar_t *buffer, size_t size, const wchar_t *format, ...)
{
    va_list args;
    va_start(args, format);
    int ret = fn(2, buffer, size, format, NULL, args);
    va_end(args);
    return ret;
}

static void check_ucrtbase_formatting(HMODULE module)
{
    narrow_format_fn narrow = (narrow_format_fn)GetProcAddress(module, "__stdio_common_vsprintf");
    wide_format_fn wide = (wide_format_fn)GetProcAddress(module, "__stdio_common_vswprintf");
    text_compare_fn compare = (text_compare_fn)GetProcAddress(module, "strcmp");
    wcompare_fn wide_compare = (wcompare_fn)GetProcAddress(module, "wcscmp");
    char text[32];
    wchar_t wide_text[520];
    REQUIRE(narrow && wide && compare && wide_compare, 43);
    REQUIRE(format_narrow(narrow, NULL, 0, "%s:%04d:%.3f", "ok", 12, 1.125) == 13, 44);
    REQUIRE(format_narrow(narrow, text, sizeof(text), "%s:%04d:%.3f", "ok", 12, 1.125) == 13 &&
            !compare(text, "ok:0012:1.125"), 45);
    REQUIRE(format_narrow(narrow, text, 4, "%ls", L"abcde") == 5 && !compare(text, "abc"), 46);
    REQUIRE(format_wide(wide, wide_text, 520, L"%ls-%X", L"cat", 474) == 7 &&
            !wide_compare(wide_text, L"cat-1DA"), 47);
    REQUIRE(format_wide(wide, wide_text, 520, L"%0512d", 42) == 512 &&
            wide_text[0] == L'0' && wide_text[510] == L'4' && wide_text[511] == L'2' && !wide_text[512], 48);
}

static void check_ucrtbase_locale(HMODULE module)
{
    check_core_crt_initializers(module);
    ctype_fn alpha = (ctype_fn)GetProcAddress(module, "isalpha");
    ctype_fn lower = (ctype_fn)GetProcAddress(module, "tolower");
    wctype_fn digit = (wctype_fn)GetProcAddress(module, "iswdigit");
    wctype_fn space = (wctype_fn)GetProcAddress(module, "iswspace");
    compare_fn compare = (compare_fn)GetProcAddress(module, "_strnicmp");
    wcompare_fn wcompare = (wcompare_fn)GetProcAddress(module, "_wcsicmp");
    strtod_fn number = (strtod_fn)GetProcAddress(module, "strtod");
    strtoll_fn signed_number = (strtoll_fn)GetProcAddress(module, "strtoll");
    strtoull_fn unsigned_number = (strtoull_fn)GetProcAddress(module, "strtoull");
    wcstol_fn wide_long = (wcstol_fn)GetProcAddress(module, "wcstol");
    wcstoll_fn wide_number = (wcstoll_fn)GetProcAddress(module, "wcstoll");
    wcstoll_fn isolated_wide_number = (wcstoll_fn)GetProcAddress(module, "_o_wcstoll");
    localeconv_fn conventions = (localeconv_fn)GetProcAddress(module, "localeconv");
    set_mode_fn thread_locale = (set_mode_fn)GetProcAddress(module, "_configthreadlocale");
    errno_fn error = (errno_fn)GetProcAddress(module, "_errno");
    REQUIRE(alpha && lower && digit && space && compare && wcompare && number &&
            signed_number && unsigned_number && wide_long && wide_number && conventions && thread_locale && error, 21);
    WCHAR *(*wide_locale)(int,const WCHAR *)=(void *)GetProcAddress(module,"_wsetlocale");
    int (*printable)(int)=(void *)GetProcAddress(module,"isprint");
    long (*nearest)(double)=(void *)GetProcAddress(module,"lrint");
    long (*nearest_float)(float)=(void *)GetProcAddress(module,"lrintf");
    long (*away)(double)=(void *)GetProcAddress(module,"lround");
    REQUIRE(wide_locale && printable && nearest && nearest_float && away &&
            (FARPROC)number==GetProcAddress(module,"strtold"), 570);
    REQUIRE(wide_locale(0,L"C") && !wcompare(wide_locale(0,NULL),L"C") &&
            printable(' ') && printable('a') && !printable(0x1f),571);
    REQUIRE(nearest(2.5)==2 && nearest_float(-2.5f)==-2 && away(2.5)==3 && away(-2.5)==-3,572);
    REQUIRE(alpha('A') && !alpha(0xc0) && lower('Z') == 'z', 22);
    REQUIRE(digit(0x0663) && space(0x3000) && !digit(0xffff), 23);
    REQUIRE(!compare("aBcD", "AbCX", 3) && !wcompare(L"AbZ", L"aBz"), 24);
    char *tail;
    wchar_t *wtail;
    REQUIRE(signed_number("  -077!", &tail, 0) == -63 && *tail == '!', 25);
    REQUIRE(unsigned_number("0x1234!", &tail, 0) == 0x1234 && *tail == '!', 26);
    REQUIRE(wide_long(L"0x100000000!", &wtail, 0) == 2147483647 && *wtail == L'!', 27);
    REQUIRE(wide_number(L"\x0663\x0664!", &wtail, 10) == 34 && *wtail == L'!', 28);
    REQUIRE(isolated_wide_number == wide_number &&
            isolated_wide_number(L" -0x100000000!", &wtail, 0) == -4294967296LL && *wtail == L'!', 49);
    REQUIRE(number("  112.5e-2!", &tail) == 1.125 && *tail == '!', 29);
    REQUIRE(number("0x1.8p+2!", &tail) == 6 && *tail == '!', 30);
    REQUIRE(conventions()->decimal_point[0] == '.' && !conventions()->thousands_sep[0], 31);
    int (*init_unsigned_lconv)(void)=(void *)GetProcAddress(module,"__initialize_lconv_for_unsigned_char");
    struct lconv *lconv=conventions();
    REQUIRE(init_unsigned_lconv && !init_unsigned_lconv() && conventions()==lconv, 563);
    REQUIRE((unsigned char)lconv->int_frac_digits==255 && (unsigned char)lconv->frac_digits==255 &&
            (unsigned char)lconv->p_cs_precedes==255 && (unsigned char)lconv->p_sep_by_space==255 &&
            (unsigned char)lconv->n_cs_precedes==255 && (unsigned char)lconv->n_sep_by_space==255 &&
            (unsigned char)lconv->p_sign_posn==255 && (unsigned char)lconv->n_sign_posn==255 &&
            lconv->decimal_point[0]=='.' && !lconv->thousands_sep[0] && !init_unsigned_lconv(), 564);
    REQUIRE(thread_locale(0) == 2 && thread_locale(1) == 2 && thread_locale(0) == 1 && thread_locale(2) == 1, 32);
    *error() = 0;
    REQUIRE(signed_number("9223372036854775808!", &tail, 10) == INT64_MAX && *tail == '!' && *error() == 34, 33);
    *error() = 0;
    REQUIRE(number("1e400!", &tail) > 1e300 && *tail == '!' && *error() == 34, 34);
}

static void check_ucrtbase_wide_text(HMODULE module)
{
    long long (*decimal)(const WCHAR *) = (void *)GetProcAddress(module, "_o__wtoi64");
    WCHAR *(*token)(WCHAR *,const WCHAR *,WCHAR **) = (void *)GetProcAddress(module, "_o_wcstok_s");
    size_t (*span)(const WCHAR *,const WCHAR *) = (void *)GetProcAddress(module, "wcsspn");
    WCHAR list[] = L";;first;second,,third";
    WCHAR *context = NULL;
    REQUIRE(decimal && token && span &&
            (FARPROC)decimal == GetProcAddress(module, "_wtoi64") &&
            (FARPROC)token == GetProcAddress(module, "wcstok_s"), 490);
    REQUIRE(decimal(L" \t-4294967296x") == -4294967296LL &&
            decimal(L"+123x") == 123 && decimal(L"no digits") == 0, 491);
    REQUIRE(span(L"abcbabd", L"abc") == 6 && span(L"ab", L"") == 0, 492);
    REQUIRE(token(list, L";,", &context) == list + 2 && list[7] == 0 &&
            token(NULL, L";,", &context) == list + 8 && list[14] == 0 &&
            token(NULL, L";,", &context) == list + 16 &&
            !token(NULL, L";,", &context) && context == list + 21, 493);
}

static void check_ucrtbase_startup(HMODULE module)
{
    set_mode_fn configure = (set_mode_fn)GetProcAddress(module, "_configure_narrow_argv");
    errno_fn argc_ptr = (errno_fn)GetProcAddress(module, "__p___argc");
    argv_fn argv_ptr = (argv_fn)GetProcAddress(module, "__p___argv");
    initialize_env_fn init_env = (initialize_env_fn)GetProcAddress(module, "_initialize_narrow_environment");
    environment_fn environment = (environment_fn)GetProcAddress(module, "_get_initial_narrow_environment");
    command_tail_fn tail = (command_tail_fn)GetProcAddress(module, "_get_narrow_winmain_command_line");
    text_compare_fn compare = (text_compare_fn)GetProcAddress(module, "strcmp");
    REQUIRE(configure && argc_ptr && argv_ptr && init_env && environment && tail && compare, 35);
    REQUIRE(!configure(1) && *argc_ptr() > 0 && *argv_ptr() && (**argv_ptr())[0], 36);
    REQUIRE(!(*argv_ptr())[*argc_ptr()] && tail(), 37);
    if (!compare(**argv_ptr(), "C:\\test path\\crt.exe"))
        REQUIRE(*argc_ptr() == 3 && !compare((*argv_ptr())[1], "-flag") &&
                !compare((*argv_ptr())[2], "two words") && !compare(tail(), "-flag \"two words\""), 38);
    REQUIRE(!configure(0) && !*argc_ptr() && !*argv_ptr(), 39);
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    BOOL (WINAPI *set_env)(const WCHAR *, const WCHAR *) =
        (void *)GetProcAddress(kernel, "SetEnvironmentVariableW");
    REQUIRE(set_env && set_env(L"EXECUTE_UCRT_PROBE", L"Mixed value"), 40);
    int (*getenv_s)(size_t *,char *,size_t,const char *)=(void *)GetProcAddress(module,"_o_getenv_s");
    char env_value[12];
    size_t env_size=0;
    REQUIRE(getenv_s && GetProcAddress(module,"rand") &&
        GetProcAddress(module,"_o_rand")==GetProcAddress(module,"rand"), 202);
    /* The system text renderer imports these private CRT aliases. */
    static const char *const text_aliases[]={
        "_o__ultow_s","_o_atan2f","_o_cosf","_o_expf","_o_iswalpha","_o_iswpunct","_o_sinf","_o_strerror","_o_tanf"
    };
    for (unsigned i=0;i<sizeof(text_aliases)/sizeof(*text_aliases);++i) {
        const char *name=text_aliases[i];
        REQUIRE(GetProcAddress(module,name) &&
            GetProcAddress(module,name)==GetProcAddress(module,name+3), 238);
    }
    REQUIRE(!getenv_s(&env_size,NULL,0,"execute_ucrt_probe") && env_size==sizeof(env_value) &&
        !getenv_s(&env_size,env_value,sizeof(env_value),"execute_ucrt_probe") &&
        !compare(env_value,"Mixed value"), 203);
    REQUIRE(getenv_s(&env_size,env_value,1,"execute_ucrt_probe")==34 &&
        env_size==sizeof(env_value) && !env_value[0], 204);
    REQUIRE(!init_env() && environment(), 40);
    BOOL found = FALSE;
    for (char **item = environment(); *item; item++)
    {
        REQUIRE(**item != '=', 41);
        if (!compare(*item, "EXECUTE_UCRT_PROBE=Mixed value")) found = TRUE;
    }
    REQUIRE(found && set_env(L"EXECUTE_UCRT_PROBE", NULL), 42);
}

static void check_ucrtbase_wide_startup(HMODULE module)
{
    int (*configure)(int) = (void *)GetProcAddress(module, "_o__configure_wide_argv");
    WCHAR ***(*argv)(void) = (void *)GetProcAddress(module, "__p___wargv");
    int *(*argc)(void) = (void *)GetProcAddress(module, "__p___argc");
    WCHAR *(*tail)(void) = (void *)GetProcAddress(module, "_o__get_wide_winmain_command_line");
    int (*init_env)(void) = (void *)GetProcAddress(module, "_o__initialize_wide_environment");
    WCHAR **(*env)(void) = (void *)GetProcAddress(module, "_get_initial_wide_environment");
    long (*to_long)(const WCHAR *) = (void *)GetProcAddress(module, "_o__wtol");
    errno_fn error = (void *)GetProcAddress(module, "_o__errno");
    wcompare_fn compare = (void *)GetProcAddress(module, "wcscmp");
    REQUIRE(configure && argv && argc && tail && init_env && env && to_long && error && compare, 57);
    REQUIRE(GetProcAddress(module, "_o_malloc") == GetProcAddress(module, "malloc") &&
            GetProcAddress(module, "_o_free") == GetProcAddress(module, "free"), 58);
    REQUIRE(!configure(1) && *argc() > 0 && *argv() && (**argv())[0] && !(*argv())[*argc()] && tail(), 59);
    if (!compare(**argv(), L"C:\\test path\\crt.exe"))
        REQUIRE(*argc() == 3 && !compare((*argv())[2], L"two words") &&
                !compare(tail(), L"-flag \"two words\""), 60);
    REQUIRE(!configure(0) && !*argc() && !*argv(), 61);
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    BOOL (WINAPI *set_env)(const WCHAR *, const WCHAR *) = (void *)GetProcAddress(kernel, "SetEnvironmentVariableW");
    REQUIRE(set_env && set_env(L"EXECUTE_UCRT_WIDE_PROBE", L"\x03a9") && !init_env() && env(), 62);
    WCHAR *(*get_wenv)(const WCHAR *)=(void *)GetProcAddress(module,"_o__wgetenv");
    int (*dup_wenv)(WCHAR **,size_t *,const WCHAR *)=(void *)GetProcAddress(module,"_o__wdupenv_s");
    free_fn release=(void *)GetProcAddress(module,"free");
    WCHAR *copy=NULL;
    size_t length=0;
    REQUIRE(get_wenv && dup_wenv && release && get_wenv(L"execute_ucrt_wide_probe") &&
        !compare(get_wenv(L"execute_ucrt_wide_probe"),L"\x03a9"), 184);
    REQUIRE(!dup_wenv(&copy,&length,L"execute_ucrt_wide_probe") && copy && length==2 &&
        !compare(copy,L"\x03a9"), 185);
    release(copy);
    int (*dup_env)(char **,size_t *,const char *)=(void *)GetProcAddress(module,"_dupenv_s");
    char *missing=(char *)1;
    REQUIRE(dup_env && !dup_env(&missing,&length,"EXECUTE_UCRT_UNSET_PROBE") && !missing && !length,573);
    BOOL found = FALSE;
    for (WCHAR **item = env(); *item; item++) {
        if (!compare(*item, L"EXECUTE_UCRT_WIDE_PROBE=\x03a9")) found = TRUE;
        REQUIRE(**item != '=', 63);
    }
    REQUIRE(found && set_env(L"EXECUTE_UCRT_WIDE_PROBE", NULL) && to_long(L" -12!") == -12, 64);
    *error() = 0;
    REQUIRE(to_long(L"2147483648") == 2147483647 && *error() == 34, 65);
}

static unsigned WINAPI crt_thread_entry(void *context)
{
    errno_fn error = context;
    if (*error()) return 1;
    *error() = 94;
    return 27;
}

static void check_ucrtbase_thread(HMODULE module)
{
    uintptr_t (*begin)(void *, unsigned, unsigned (WINAPI *)(void *), void *, unsigned, unsigned *) =
        (void *)GetProcAddress(module, "_o__beginthreadex");
    errno_fn error = (void *)GetProcAddress(module, "_o__errno");
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    DWORD (WINAPI *wait)(HANDLE, DWORD) = (void *)GetProcAddress(kernel, "WaitForSingleObject");
    BOOL (WINAPI *code)(HANDLE, DWORD *) = (void *)GetProcAddress(kernel, "GetExitCodeThread");
    BOOL (WINAPI *close)(HANDLE) = (void *)GetProcAddress(kernel, "CloseHandle");
    REQUIRE(begin && error && wait && code && close, 66);
    *error() = 31;
    unsigned tid = 0;
    HANDLE thread = (HANDLE)begin(NULL, 0, crt_thread_entry, error, 0, &tid);
    DWORD result;
    REQUIRE(thread && tid && wait(thread, INFINITE) == WAIT_OBJECT_0 &&
            code(thread, &result) && result == 27 && close(thread) && *error() == 31, 67);
}

static void check_aligned_heap(HMODULE module)
{
    void *(*allocate)(size_t,size_t,size_t)=(void *)required(module,"_o__aligned_offset_malloc");
    void *(*resize)(void *,size_t,size_t,size_t,size_t)=(void *)required(module,"_aligned_offset_recalloc");
    size_t (*size)(void *,size_t,size_t)=(void *)required(module,"_aligned_msize");
    void (*release)(void *)=(void *)required(module,"_o__aligned_free");
    unsigned char *p=allocate(13,64,3);
    REQUIRE(p && !(((uintptr_t)p+3)%64) && size(p,64,3)==13,228);
    p[12]=93;
    p=resize(p,2,24,64,3);
    REQUIRE(p && !(((uintptr_t)p+3)%64) && p[12]==93 && !p[13] && !p[47],229);
    release(p);
    REQUIRE(!allocate(8,7,0) && !allocate(8,8,8) && !allocate(SIZE_MAX,32,0),230);
}

static void check_ucrtbase_native_compiler_imports(HMODULE module)
{
    int (*is_ascii)(int)=(void *)GetProcAddress(module,"__isascii");
    unsigned (*clear_fp)(void)=(void *)GetProcAddress(module,"_clearfp");
    unsigned (*control_fp)(unsigned,unsigned)=(void *)GetProcAddress(module,"_controlfp");
    int (*compare_memory)(const void *,const void *,size_t)=(void *)GetProcAddress(module,"_o__memicmp");
    double (*to_double)(const char *)=(void *)GetProcAddress(module,"_o_atof");
    LONGLONG (*to_integer)(const char *)=(void *)GetProcAddress(module,"_o__atoi64");
    int (*concat)(char *,size_t,const char *)=(void *)GetProcAddress(module,"_o_strcat_s");
    REQUIRE(is_ascii && clear_fp && control_fp && compare_memory && to_double && to_integer && concat, 190);
    REQUIRE(is_ascii(0) && is_ascii(127) && !is_ascii(-1) && !is_ascii(128), 191);
    unsigned csr,new_csr;
    __asm__ volatile("stmxcsr %0":"=m"(csr));
    new_csr=csr|0x20;
    __asm__ volatile("ldmxcsr %0"::"m"(new_csr));
    REQUIRE((clear_fp()&1) && !clear_fp(), 192);
    REQUIRE((control_fp(0x200,0x300)&0x300)==0x200, 193);
    __asm__ volatile("stmxcsr %0":"=m"(new_csr));
    REQUIRE((new_csr&0x6000)==0x4000, 194);
    int (*get_round)(void)=(void *)GetProcAddress(module,"fegetround");
    int (*set_round)(int)=(void *)GetProcAddress(module,"fesetround");
    int (*float_rounds)(void)=(void *)GetProcAddress(module,"__fpe_flt_rounds");
    int (*set_control)(unsigned *,unsigned,unsigned)=(void *)GetProcAddress(module,"_controlfp_s");
    unsigned current=0;
    REQUIRE(get_round && set_round && float_rounds && set_control && get_round()==0x200 &&
        float_rounds()==2 && set_round(1) && get_round()==0x200, 1670);
    REQUIRE(!set_round(0x100) && float_rounds()==3 && !set_round(0x300) && !float_rounds() &&
        !set_control(&current,0,0x300) && !(current&0x300) && float_rounds()==1, 1671);
    __asm__ volatile("ldmxcsr %0"::"m"(csr));
    char text[8]="cup";
    REQUIRE(!compare_memory("TeST","test",4) && compare_memory("A","z",1)<0 &&
        to_double("1.25")==1.25 && to_integer("-9223372036854775808")==INT64_MIN &&
        !concat(text,sizeof(text),"oid") && text[3]=='o' && text[6]=='\0', 195);
}

static void check_ucrtbase_native_compiler_paths(HMODULE module)
{
    char *(*fullpath)(char *,const char *,size_t)=(void *)GetProcAddress(module,"_o__fullpath");
    WCHAR *(*wide_path)(WCHAR *,const WCHAR *,size_t)=(void *)GetProcAddress(module,"_o__wfullpath");
    int (*makepath)(WCHAR *,size_t,const WCHAR *,const WCHAR *,const WCHAR *,const WCHAR *)=
        (void *)GetProcAddress(module,"_o__wmakepath_s");
    int (*mbcompare)(const unsigned char *,const unsigned char *)=(void *)GetProcAddress(module,"_o__mbscmp");
    size_t (*mblength)(const char *)=(void *)GetProcAddress(module,"_o__mbstrlen");
    char *(*demangle)(char *,const char *,int,void *(*)(size_t),free_fn,unsigned short)=
        (void *)GetProcAddress(module,"__unDName");
    void *(*allocate)(size_t)=(void *)GetProcAddress(module,"malloc");
    free_fn release=(void *)GetProcAddress(module,"free");
    text_compare_fn compare=(void *)GetProcAddress(module,"strcmp");
    wcompare_fn wide_compare=(void *)GetProcAddress(module,"wcscmp");
    REQUIRE(fullpath && wide_path && makepath && mbcompare && mblength && demangle &&
        allocate && release && compare && wide_compare, 186);
    char path[64];
    WCHAR wide[64];
    REQUIRE(fullpath(path,"C:\\a\\..\\main.hlsl",sizeof(path))==path &&
        !compare(path,"C:\\main.hlsl") &&
        wide_path(wide,L"C:\\a\\..\\main.hlsl",64)==wide &&
        !wide_compare(wide,L"C:\\main.hlsl"), 187);
    REQUIRE(!makepath(wide,64,L"C:",L"\\shaders",L"main",L"hlsl") &&
        !wide_compare(wide,L"C:\\shaders\\main.hlsl") &&
        mbcompare((const unsigned char *)"Ab",(const unsigned char *)"ab")<0 &&
        mblength("\x81\xa0")==2, 188);
    REQUIRE(demangle(path,"?shader@@YAXXZ",sizeof(path),allocate,release,0)==path &&
        !compare(path,"void __cdecl shader(void)"), 189);
}

static void check_ucrtbase_native_compiler_descriptors(HMODULE module)
{
    int (*open_fd)(intptr_t,int)=(void *)GetProcAddress(module,"_o__open_osfhandle");
    LONGLONG (*file_length)(int)=(void *)GetProcAddress(module,"_o__filelengthi64");
    LONGLONG (*seek)(int,LONGLONG,int)=(void *)GetProcAddress(module,"_o__lseeki64");
    int (*read_fd)(int,void *,unsigned)=(void *)GetProcAddress(module,"_o__read");
    int (*close_fd)(int)=(void *)GetProcAddress(module,"_o__close");
    LONG (*tell)(void *)=(void *)GetProcAddress(module,"_o_ftell");
    void *(*open_stream)(const WCHAR *,const WCHAR *,int)=(void *)GetProcAddress(module,"_wfsopen");
    int (*get_byte)(void *)=(void *)GetProcAddress(module,"fgetc");
    int (*close_stream)(void *)=(void *)GetProcAddress(module,"fclose");
    REQUIRE(open_fd && file_length && seek && read_fd && close_fd &&
        tell && open_stream && get_byte && close_stream, 196);
    WCHAR filename[MAX_PATH];
    REQUIRE(GetModuleFileNameW(NULL,filename,MAX_PATH)>0,197);
    HANDLE handle=CreateFileW(filename,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    REQUIRE(handle!=INVALID_HANDLE_VALUE,198);
    char signature[2];
    int fd=open_fd((intptr_t)handle,0x8000);
    REQUIRE(fd>=3 && seek(fd,1,FILE_BEGIN)==1 && file_length(fd)>32 &&
        seek(fd,0,FILE_CURRENT)==1 && seek(fd,0,FILE_BEGIN)==0 &&
        read_fd(fd,signature,sizeof(signature))==2 && signature[0]=='M' && signature[1]=='Z', 199);
    REQUIRE(!close_fd(fd) && !CloseHandle(handle) && seek(fd,0,FILE_BEGIN)==-1, 200);
    void *stream=open_stream(filename,L"rb",0x40);
    REQUIRE(stream && tell(stream)==0 && get_byte(stream)=='M' && tell(stream)==1 && !close_stream(stream), 201);
}

static void check_ucrtbase_dwm_imports(HMODULE module)
{
    short (*classify)(float)=(void *)GetProcAddress(module,"_o__fdclass");
    short (*ftest)(float *)=(void *)GetProcAddress(module,"_fdtest");
    short (*dtest)(double *)=(void *)GetProcAddress(module,"_dtest");
    float f=-1.5f;
    float (*exp2_f)(float)=(void *)GetProcAddress(module,"exp2f");
    float (*log2_f)(float)=(void *)GetProcAddress(module,"log2f");
    float (*hypot_f)(float,float)=(void *)GetProcAddress(module,"_hypotf");
    double (*trunc_d)(double)=(void *)GetProcAddress(module,"trunc");
    REQUIRE(exp2_f && log2_f && hypot_f && trunc_d && exp2_f(-2)==0.25f &&
        log2_f(8)==3 && hypot_f(3,4)==5 && trunc_d(-2.9)==-2,1681);
    double d=-0.0;
    REQUIRE(ftest && dtest && ftest(&f)==-1 && dtest(&d)==0 &&
        f==-1.5f && (FARPROC)dtest==GetProcAddress(module,"_ldtest"), 1680);
    int (*compare)(const WCHAR *,const WCHAR *,void *)=(void *)GetProcAddress(module,"_o__wcsicmp_l");
    int (*print_line)(const char *)=(void *)GetProcAddress(module,"puts");
    void *(*stream)(unsigned)=(void *)GetProcAddress(module,"__acrt_iob_func");
    int (*flush)(void *)=(void *)GetProcAddress(module,"fflush");
    REQUIRE(classify && compare && print_line && stream && flush &&
        (FARPROC)classify==GetProcAddress(module,"_fdclass") &&
        (FARPROC)compare==GetProcAddress(module,"_wcsicmp_l"),205);
    REQUIRE(classify(0.0f)==0 && classify(1.0f)==-1 &&
        !compare(L"Execute",L"eXECUTE",NULL) && compare(L"alpha",L"beta",NULL)<0,206);
    HANDLE output=GetStdHandle(STD_OUTPUT_HANDLE);
    if (!output || output==INVALID_HANDLE_VALUE) {
        output=CreateFileW(L"CONOUT$",GENERIC_WRITE,FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
        REQUIRE(output!=INVALID_HANDLE_VALUE && SetStdHandle(STD_OUTPUT_HANDLE,output),207);
    }
    REQUIRE(print_line("UCRT puts probe")==0 && print_line("")==0 && !flush(stream(1)),208);
}

static void check_ucrtbase_short_copies(HMODULE module)
{
    typedef void *(__cdecl *copy_fn)(void *, const void *, size_t);
    copy_fn functions[] = {
        (copy_fn)required(module, "memcpy"), (copy_fn)required(module, "memmove")
    };
    BYTE *pages = VirtualAlloc(NULL, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    DWORD old;
    REQUIRE(pages && VirtualProtect(pages + 4096, 4096, PAGE_NOACCESS, &old), 209);
    BYTE *p = pages + 4096 - 40;
    for (unsigned f = 0; f < 2; ++f) {
        for (unsigned n = 0; n <= 33; ++n) {
            // Either end may touch the inaccessible page. Include identical
            // addresses and overlap in both directions.
            for (unsigned mode = 0; mode < 3; ++mode) {
                unsigned src = 40 - n - (mode == 1), dst = 40 - n - (mode == 2);
                for (unsigned i = 0; i < 40; ++i) p[i] = (BYTE)i;
                REQUIRE(functions[f](p + dst, p + src, n) == p + dst, 210);
                for (unsigned i = 0; i < 40; ++i) {
                    unsigned expected = i >= dst && i < dst + n ? src + (i - dst) : i;
                    REQUIRE(p[i] == expected, 211);
                }
            }
        }
    }
    REQUIRE(VirtualFree(pages, 0, MEM_RELEASE), 212);
}

static void check_ucrtbase_bulk_compare(HMODULE module)
{
    int (__cdecl *compare)(const void *, const void *, size_t) = (void *)required(module, "memcmp");
    BYTE a[276], b[276];
    for (unsigned i = 0; i < 273; ++i) a[i + 1] = b[i + 2] = (BYTE)i;
    REQUIRE(!compare(a + 1, b + 2, 273), 213);
    for (unsigned i = 248; i < 273; ++i) {
        // A larger later byte must not change the sign inside a word.
        BYTE original = a[i + 1];
        a[i + 1] = 0;
        b[i + 2] = 0xff;
        a[i + 2] = 0xff;
        b[i + 3] = 0;
        REQUIRE(compare(a + 1, b + 2, 273) < 0 && compare(b + 2, a + 1, 273) > 0, 214);
        a[i + 1] = b[i + 2] = original;
        a[i + 2] = b[i + 3] = (BYTE)(i + 1);
    }
}

static void check_ucrtbase(void)
{
    HMODULE module = LoadLibraryW(L"ucrtbase.dll");
    REQUIRE(module, 1);
    check_ucrtbase_short_copies(module);
    check_ucrtbase_bulk_compare(module);
    check_aligned_heap(module);
    secure_copy copy = (secure_copy)GetProcAddress(module, "wcsncpy_s");
    calloc_fn allocate = (calloc_fn)GetProcAddress(module, "calloc");
    realloc_fn resize = (realloc_fn)GetProcAddress(module, "realloc");
    free_fn release = (free_fn)GetProcAddress(module, "free");
    errno_fn error = (errno_fn)GetProcAddress(module, "_errno");
    table_fn init = (table_fn)GetProcAddress(module, "_initialize_onexit_table");
    table_fn execute = (table_fn)GetProcAddress(module, "_execute_onexit_table");
    register_fn record = (register_fn)GetProcAddress(module, "_register_onexit_function");
    REQUIRE(copy && allocate && resize && release && error && init && execute && record, 2);

    wchar_t buffer[3];
    REQUIRE(copy(buffer, 3, L"wide", SIZE_MAX) == 80, 3);
    REQUIRE(buffer[0] == L'w' && buffer[1] == L'i' && !buffer[2], 4);
    unsigned char *bytes = allocate(2, 2);
    REQUIRE(bytes && !(bytes[0] | bytes[1] | bytes[2] | bytes[3]), 5);
    bytes[3] = 57;
    bytes = resize(bytes, 17);
    REQUIRE(bytes && bytes[3] == 57, 6);
    release(bytes);
    REQUIRE(!allocate(SIZE_MAX, 2) && *error() == 12, 7);

    exit_table table = {0};
    REQUIRE(!init(&table), 8);
    REQUIRE(!record(&table, exit_first) && !record(&table, exit_second), 9);
    REQUIRE(!execute(&table) && exit_sequence == 21, 10);
    REQUIRE(!execute(&table) && exit_sequence == 21, 11);

    commode_fn commode = (commode_fn)GetProcAddress(module, "__p__commode");
    set_mode_fn set_mode = (set_mode_fn)GetProcAddress(module, "_set_fmode");
    get_mode_fn get_mode = (get_mode_fn)GetProcAddress(module, "_get_fmode");
    app_type_fn app_type = (app_type_fn)GetProcAddress(module, "_set_app_type");
    set_math_handler_fn math_handler = (set_math_handler_fn)GetProcAddress(module, "__setusermatherr");
    scale_fn scale = (scale_fn)GetProcAddress(module, "ldexp");
    REQUIRE(commode && set_mode && get_mode && app_type && math_handler && scale, 12);
    REQUIRE(!*commode(), 13);
    *commode() = 1;
    REQUIRE(*commode() == 1, 14);
    *commode() = 0;
    app_type(2);
    int mode = 0;
    REQUIRE(!get_mode(&mode) && mode == 0x4000, 15);
    REQUIRE(!set_mode(0x8000) && !get_mode(&mode) && mode == 0x8000, 16);
    REQUIRE(!set_mode(0x4000), 17);
    REQUIRE(scale(0.25, 3) == 2, 18);
    math_handler(on_math_error);
    REQUIRE(scale(1, 1024) == 57, 19);
    math_handler(NULL);
    *error() = 0;
    REQUIRE(scale(1, 1024) > 1 && *error() == 34, 20);
    check_ucrtbase_locale(module);
    check_ucrtbase_wide_text(module);
    check_ucrtbase_startup(module);
    check_ucrtbase_wide_startup(module);
    check_ucrtbase_thread(module);
    check_ucrtbase_formatting(module);
    check_ucrtbase_native_compiler_imports(module);
    check_ucrtbase_native_compiler_paths(module);
    check_ucrtbase_native_compiler_descriptors(module);
    check_ucrtbase_dwm_imports(module);
}

#undef REQUIRE
