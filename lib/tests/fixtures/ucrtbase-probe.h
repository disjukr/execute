/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>
#include <stdint.h>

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

static int exit_sequence;
static void exit_first(void) { exit_sequence = 10 * exit_sequence + 1; }
static void exit_second(void) { exit_sequence = 10 * exit_sequence + 2; }
static int on_math_error(struct math_exception *error)
{
    if (error->type != 3 || error->arg1 != 1.0 || error->arg2 != 1024) return 0;
    error->retval = 57;
    return 1;
}

#define REQUIRE(condition, code) do { if (!(condition)) ExitProcess(100 + (code)); } while (0)

static void check_ucrtbase(void)
{
    HMODULE module = LoadLibraryW(L"ucrtbase.dll");
    REQUIRE(module, 1);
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
}

#undef REQUIRE
