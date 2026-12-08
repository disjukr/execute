/* SPDX-License-Identifier: GPL-2.0-or-later */
.text
.globl fixture_outer, outer_return
.seh_proc fixture_outer
fixture_outer:
    pushq %r12
    .seh_pushreg %r12
    subq $32,%rsp
    .seh_stackalloc 32
    .seh_endprologue
    movabsq $0x1122334455667788,%r12
    call frame_start
outer_return:
    nop
    addq $32,%rsp
    popq %r12
    ret
.seh_endproc

.globl frame_start, frame_pushed, frame_body, frame_epilogue, frame_end, frame_handler
.seh_proc frame_start
frame_start:
    pushq %r12
    .seh_pushreg %r12
frame_pushed:
    subq $32,%rsp
    .seh_stackalloc 32
    .seh_endprologue
    movabsq $0x8877665544332211,%r12
    leaq context(%rip),%rcx
    call RtlCaptureContext
frame_body:
    nop
    call fixture_emit
frame_epilogue:
    addq $32,%rsp
    popq %r12
    ret
frame_end:
    .seh_handler frame_handler,@except
    .seh_handlerdata
    .long 0x93021bad
    .text
.seh_endproc

frame_handler:
    movl $199,%ecx
    jmp ExitProcess

.globl metadata_absent
metadata_absent:
    nop
    ret
