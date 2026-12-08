/* SPDX-License-Identifier: GPL-2.0-or-later */
.text
.macro raise_frame name,after,language=0
.globl \name,\after
.seh_proc \name
\name:
    pushq %r12
    .seh_pushreg %r12
    subq $32,%rsp
    .seh_stackalloc 32
    .seh_endprologue
    movabsq $0x1122334455667788,%r12
    call ExecuteRtlRaiseIngressFixtureV1
\after:
    nop
    movl $193,%ecx
    call ExitProcess
.if \language
    .seh_handler language_sentinel,@except
    .seh_handlerdata
    .long 0x503aeb61
    .text
.endif
.seh_endproc
.endm
raise_frame call_owned,captured_caller_pc
raise_frame call_with_language,captured_language_pc,1

language_sentinel:
    movl $194,%ecx
    jmp ExitProcess
