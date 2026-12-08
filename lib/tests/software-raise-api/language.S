/* SPDX-License-Identifier: GPL-2.0-or-later */
.text
.globl call_with_language
.seh_proc call_with_language
call_with_language:
    subq $40,%rsp
    .seh_stackalloc 40
    .seh_endprologue
    callq *__imp_RaiseException(%rip)
    nop
    movl $208,%ecx
    call ExitProcess
    .seh_handler language_sentinel,@except
    .seh_handlerdata
    .long 0x503aeb61
    .text
.seh_endproc
language_sentinel:
    movl $209,%ecx
    jmp ExitProcess
