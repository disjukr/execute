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
