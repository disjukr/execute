# SPDX-License-Identifier: MIT
# Two steady call sites share the same register-indirect jump.
# Its target alternates every time. Each leaf takes both branch arms.
.text
.globl start
.seh_proc start
start:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    movl $1000000, %r8d
    xorl %eax, %eax
loop:
    leaq first(%rip), %r11
    callq dispatch
    leaq second(%rip), %r11
    callq dispatch
    decl %r8d
    jne loop
    cmpl $6000000, %eax
    movl $1, %eax
    jne done
    movl $42, %eax
done:
    addq $40, %rsp
    retq
.seh_endproc

.p2align 5
dispatch:
    jmpq *%r11

.p2align 5
first:
    addl $2, %eax
    testb $1, %r8b
    jne odd
    incl %eax
odd:
    retq

.p2align 5
second:
    addl $3, %eax
    testb $2, %r8b
    jne high
    incl %eax
high:
    retq
