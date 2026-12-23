# SPDX-License-Identifier: MIT
# Multiple callers make each shared accessor hot independently. With a
# single call site kwemu can compile both callees into the caller's region
# before either DLL address is hot enough for a separate notification.
.text
.globl start
.seh_proc start
start:
    pushq %rbx
    .seh_pushreg %rbx
    subq $32, %rsp
    .seh_stackalloc 32
    .seh_endprologue
    movl $37500, %ebx
loop:
    .rept 8
    movl %ebx, %ecx
    callq *__imp_RtlSetLastWin32Error(%rip)
    callq *__imp_GetLastError(%rip)
    cmpl %ebx, %eax
    jne failed
    leal 1(%rbx), %ecx
    callq *__imp_SetLastError(%rip)
    callq *__imp_RtlGetLastWin32Error(%rip)
    decl %eax
    cmpl %ebx, %eax
    jne failed
    movl %ebx, %ecx
    callq *__imp_RtlRestoreLastWin32Error(%rip)
    cmpl %ebx, %gs:0x68
    jne failed
    callq *__imp_RtlGetLastNtStatus(%rip)
    cmpl %gs:0x1250, %eax
    jne failed
    callq *__imp_RtlGetCurrentPeb(%rip)
    cmpq %gs:0x60, %rax
    jne failed
    .endr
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
