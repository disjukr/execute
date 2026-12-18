/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Use Wine's stack-based SEH on i386. The MinGW SDK names the link
 * Next and declares a stdcall handler with untyped frame arguments. */
#define Prev Next
#include <wine/exception.h>
#undef Prev
#define __ASM_GLOBAL_FUNC(name,code) __asm__(".text\n.globl _" #name "\n_" #name ":\n\t" code "\n");
#define __ASM_STDCALL(name,n) "_" name "@" #n
#define __ASM_CFI(text)
#include "wine-i386-except.inc"
#undef __ASM_CFI
#undef __ASM_STDCALL
#undef __ASM_GLOBAL_FUNC

static EXCEPTION_DISPOSITION WINAPI wine_page_fault_handler(EXCEPTION_RECORD *record,void *frame,
                                                            CONTEXT *context,void *dispatch)
{
    return __wine_exception_handler_page_fault(record,frame,context,dispatch);
}
#undef __EXCEPT_PAGE_FAULT
#define __EXCEPT_PAGE_FAULT __EXCEPT_HANDLER(wine_page_fault_handler)
