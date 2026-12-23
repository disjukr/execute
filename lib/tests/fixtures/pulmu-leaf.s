# SPDX-License-Identifier: MIT
# Exercise two independently linked Win64 DLL functions with live arguments,
# stack returns and observable thread-local state on every iteration.
.text
.globl start
.seh_proc start
start:
    pushq %rbx
    .seh_pushreg %rbx
    subq $32, %rsp
    .seh_stackalloc 32
    .seh_endprologue
    movl $1000000, %ebx
loop:
    movl %ebx, %ecx
    callq *__imp_RtlSetLastWin32Error(%rip)
    callq *__imp_RtlGetLastWin32Error(%rip)
    cmpl %ebx, %eax
    jne failed
    decl %ebx
    jne loop
    movl $42, %eax
    jmp done
failed:
    movl $1, %eax
done:
    addq $32, %rsp
    popq %rbx
    retq
.seh_endproc
