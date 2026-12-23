# SPDX-License-Identifier: MIT
# Indirect call and return on different executable pages. Check the sum
# and unwind through the regular process gate after the loop changes path.
.text
.globl start
.seh_proc start
start:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    xorl %eax, %eax
    movl $8000000, %ecx
    leaq accumulate(%rip), %r8
loop:
    callq *%r8
    decl %ecx
    jnz loop
    movabsq $32000004000000, %rdx
    cmpq %rdx, %rax
    movl $1, %eax
    jne done
    movl $42, %eax
done:
    addq $40, %rsp
    retq
.seh_endproc

.p2align 12
.seh_proc accumulate
accumulate:
    .seh_endprologue
    addq %rcx, %rax
    retq
.seh_endproc
