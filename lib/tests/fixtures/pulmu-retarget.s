# SPDX-License-Identifier: MIT
# Two stable phases at the same indirect call. A stale prediction must
# leave RSP and the running sum correct, then let the fallback get hot.
.text
.globl start
.seh_proc start
start:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    xorl %eax, %eax
    movl $8000000, %ecx
    leaq first(%rip), %r8
loop:
    callq *%r8
    decl %ecx
    cmpl $4000000, %ecx
    je change
    testl %ecx, %ecx
    jne loop
    cmpq $16000000, %rax
    movl $1, %eax
    jne done
    movl $42, %eax
done:
    addq $40, %rsp
    retq
change:
    leaq second(%rip), %r8
    jmp loop
.seh_endproc

.p2align 12
.seh_proc first
first:
    .seh_endprologue
    incq %rax
    retq
.seh_endproc

.p2align 12
.seh_proc second
second:
    .seh_endprologue
    addq $3, %rax
    retq
.seh_endproc
