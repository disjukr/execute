# SPDX-License-Identifier: MIT
# These overlapping loads must observe guest memory independently.
# Tier 2 can reuse the first address translation for the smaller reads.
.text
.globl start
.seh_proc start
start:
    .seh_endprologue
    leaq 8(%rsp), %rdx
    movabsq $0x0101010101010101, %r8
    movq %r8, (%rdx)
    xorl %eax, %eax
    movl $8000000, %ecx
.p2align 5
loop:
    movq (%rdx), %r8
    addb 1(%rdx), %r8b
    addb 3(%rdx), %r8b
    addb 5(%rdx), %r8b
    addb 7(%rdx), %r8b
    movzbl %r8b, %r8d
    addl %r8d, %eax
    decl %ecx
    jne loop
    cmpl $40000000, %eax
    jne fail
    movl $42, %eax
    retq
fail:
    movl $1, %eax
    retq
.seh_endproc
