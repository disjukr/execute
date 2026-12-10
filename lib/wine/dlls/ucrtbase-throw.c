/* AMD64 throw metadata from pinned Wine msvcrt/cxx.h and cppexcept.h.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

#define CXX_EXCEPTION 0xe06d7363u
#define TYPE_FLAG_WINRT 16
#define CXX_FRAME_MAGIC_VC6 0x19930520
#define CXX_EXCEPTION_PARAMS 4

typedef struct {
    UINT flags;
    UINT destructor;
    UINT custom_handler;
    UINT type_info_table;
} cxx_exception_type;

typedef struct winrt_exception_info {
    WCHAR *description;
    WCHAR *restricted_desc;
    void *unknown1;
    void *unknown2;
    HRESULT hr;
    void *error_info;
    const cxx_exception_type *exception_type;
    UINT32 unknown3;
    void (WINAPI *set_exception_info)(struct winrt_exception_info **);
} winrt_exception_info;

/* Mark the perpetually raising loop's return site as a body instruction.
 * The guest's bounded unwinder distinguishes it from a jump epilogue. */
#define RaiseException(code, flags, count, args) do { \
    RaiseException(code, flags, count, args); \
    __asm__ volatile("nop"); \
} while (0)
#include "wine-ucrt-throw.inc"
#undef RaiseException

#include <unknwn.h>
#define CXX_FRAME_MAGIC_VC8 0x19930522
#define TRACE(...) ((void)0)
#define TRACE_(channel) TRACE
#define TRACE_ON(channel) 0
#define DUMP_SCOPE_TABLE(...) ((void)0)
#define IUnknown_Release(value) ((value)->lpVtbl->Release(value))
typedef SCOPE_TABLE_AMD64 SCOPE_TABLE;
typedef void (WINAPI *PTERMINATION_HANDLER)(BOOLEAN,void *);
typedef LONG (WINAPI *PEXCEPTION_FILTER)(EXCEPTION_POINTERS *,void *);
#define __C_specific_handler execute_c_specific_handler
#include "wine-ucrt-handler.inc"
