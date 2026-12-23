# SPDX-License-Identifier: MIT
# The first load crosses a data page for one million calls. The next
# million calls use a single page at the same PC, with a different value.
# Both phases must execute even when the translator hands off to kwemu.
.text
.globl start
.seh_proc start
start:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    leaq split(%rip), %rdx
    movl $17, %r9d
    movl $2000000, %r8d
loop:
    callq load
    cmpq %r9, %rax
    jne fail
    decl %r8d
    jz done
    cmpl $1000000, %r8d
    jne loop
    leaq aligned(%rip), %rdx
    movl $42, %r9d
    jmp loop
fail:
    movl $1, %eax
done:
    addq $40, %rsp
    retq
.seh_endproc

.p2align 5
load:
    movq (%rdx), %rax
    retq

.data
.p2align 12
aligned:
    .quad 42
.fill 4085, 1, 0
split:
    .quad 17
