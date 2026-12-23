# SPDX-License-Identifier: MIT
# The caller and its leaf live on different executable pages. The
# continuation alternates between two paths, preventing a fixed cycle.
.text
.globl start
.seh_proc start
start:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    xorl %eax, %eax
    xorl %r10d, %r10d
    movl $2000000, %ecx
    leaq accumulate(%rip), %r8
    leaq loop(%rip), %r9
.p2align 5
loop:
    movl $3, %edx
    callq *%r8
    testb $1, %cl
    je even
    incl %r10d
even:
    decl %ecx
    je verify
    jmpq *%r9
verify:
    cmpl $1000000, %r10d
    jne fail
    movabsq $2000001000000, %rdx
    cmpq %rdx, %rax
    jne fail
    movl $42, %eax
done:
    addq $40, %rsp
    retq
fail:
    movl $1, %eax
    jmp done
.seh_endproc

.p2align 12
.seh_proc accumulate
accumulate:
    .seh_endprologue
    cmpl $3, %edx
    jne bad
    addq %rcx, %rax
    retq
bad:
    xorl %eax, %eax
    retq
.seh_endproc
