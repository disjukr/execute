/* AMD64 C++ frame-handler ABI and implementation from pinned Wine msvcrt.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define COBJMACROS
#include <windows.h>
#include <unknwn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "wine/asm.h"
#include "ucrtbase-thread-data.h"
#define TRACE(...) ((void)0)
#define TRACE_ON(channel) 0
#define TRACE_EXCEPTION_TYPE(...) ((void)0)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)
#define FIXME(...) ((void)0)
#define dump_function_descr(...) ((void)0)
#define __TRY __try
#define __EXCEPT_CTX(func,ctx) __except((func)(GetExceptionInformation(),ctx))
#define __FINALLY_CTX(func,ctx) __finally { (func)(!AbnormalTermination(),ctx); }
#define __ENDTRY
void terminate(void);
int *CDECL __processing_throw(void);
void **CDECL __current_exception(void);
void **CDECL __current_exception_context(void);
typedef void (CDECL *_se_translator_function)(unsigned int, EXCEPTION_POINTERS *);
#define __CxxFrameHandler execute_cxx_frame_handler
#include "wine-ucrt-frame.inc"
#include "wine-ucrt-frame4.inc"

/* The VC++ projection stores the WinRT exception metadata immediately
 * before the interface pointer. For ordinary C++ throws, match all catchable
 * base classes with the same Wine helper used by the frame handler. */
void *CDECL __GetPlatformExceptionInfo(int *bad_alloc)
{
    static const type_info allocation_error={.mangled=".?AVbad_alloc@std@@"};
    EXCEPTION_RECORD *record=*__current_exception();
    *bad_alloc=0;
    if (!record || record->ExceptionCode!=CXX_EXCEPTION ||
        record->NumberParameters!=CXX_EXCEPTION_PARAMS) return NULL;
    cxx_exception_type *type=(void *)record->ExceptionInformation[2];
    if (!type) return NULL;
    if (type->flags&TYPE_FLAG_WINRT) {
        void ***object=(void *)record->ExceptionInformation[1];
        return object && *object ? (*object)[-1] : NULL;
    }
    if (type->type_info_table)
        *bad_alloc=find_caught_type(type,record->ExceptionInformation[3],&allocation_error,
                                    TYPE_FLAG_CONST|TYPE_FLAG_VOLATILE)!=NULL;
    return NULL;
}

EXCEPTION_DISPOSITION WINAPI execute_c_specific_handler(EXCEPTION_RECORD *, void *,
    CONTEXT *, DISPATCHER_CONTEXT *);

EXCEPTION_DISPOSITION WINAPI __C_specific_handler_noexcept(EXCEPTION_RECORD *record,
    void *frame, CONTEXT *context, DISPATCHER_CONTEXT *dispatch)
{
    EXCEPTION_DISPOSITION result=execute_c_specific_handler(record,frame,context,dispatch);
    if (!(record->ExceptionFlags & EXCEPTION_UNWIND) && record->ExceptionCode==CXX_EXCEPTION &&
        result==ExceptionContinueSearch)
    {
        *__current_exception()=record;
        *__current_exception_context()=context;
        terminate();
    }
    return result;
}
