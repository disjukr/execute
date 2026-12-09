/* SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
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

static int exit_sequence;
static void exit_first(void) { exit_sequence = 10 * exit_sequence + 1; }
static void exit_second(void) { exit_sequence = 10 * exit_sequence + 2; }

#define REQUIRE(condition, code) do { if (!(condition)) ExitProcess(code); } while (0)

void mainCRTStartup(void)
{
    HMODULE module = LoadLibraryW(L".\\execute-ucrtbase-check.dll");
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
    ExitProcess(42);
}
