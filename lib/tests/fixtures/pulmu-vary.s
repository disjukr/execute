# SPDX-License-Identifier: MIT
# A single indirect CALL always enters the same trampoline, but the jump
# destination changes on every invocation. The callee effect must vary.
.text
.globl start
.seh_proc start
start:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    movl $2000000, %r8d
    xorl %eax, %eax
    leaq first(%rip), %r11
    leaq second(%rip), %rdx
    leaq gate(%rip), %r10
loop:
    xchgq %r11, %rdx
    callq *%r10
    decl %r8d
    jne loop
    cmpl $5000000, %eax
    jne fail
    movl $42, %eax
    jmp done
fail:
    movl $1, %eax
done:
    addq $40, %rsp
    retq
.seh_endproc

.p2align 5
gate:
    jmpq *%r11
.p2align 5
first:
    addl $2, %eax
    retq
.p2align 5
second:
    addl $3, %eax
    retq
