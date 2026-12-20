.section .rdata,"dr"
.p2align 4
xmm_values:
    .quad 0x1111222233334444, 0x5555666677778888
    .quad 0x9999aaaabbbbcccc, 0xddddeeeeffff0001
capture_mxcsr:
    .long 0x3f80

.text
.globl capture
capture:
    pushq %rbx
    pushq %rbp
    pushq %rsi
    pushq %rdi
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $56, %rsp
    /* Probe past the entire guard range. The caller's RSP excludes the
       return address. An exact page boundary must not grow an extra page. */
    movq %gs:16, %rbx
    subq $0x10000, %rbx
    movq %rsp, %rax
    subq %rbx, %rax
    movq %rax, %r8
    movq %rsp, %rdx
    call *__imp___chkstk(%rip)
    cmpq %r8, %rax
    jne 2f
    cmpq %rdx, %rsp
    jne 2f
    cmpq %gs:16, %rbx
    jne 2f
    incq %rax
    call *__imp___chkstk(%rip)
    subq $4096, %rbx
    cmpq %gs:16, %rbx
    je 1f
2:
    int3
1:
    stmxcsr 32(%rsp)
    movdqu %xmm15, 40(%rsp)
    ldmxcsr capture_mxcsr(%rip)
    movdqa xmm_values(%rip), %xmm0
    movdqa xmm_values+16(%rip), %xmm15
    fninit /* Establish a known x87 stack before testing the capture. */
    fnstcw observed+32(%rip)
    fld1
    movq %rsp, observed(%rip)
    leaq captured(%rip), %rax
    movq %rax, observed+8(%rip)
    movw %cs, observed+20(%rip)
    movw %ds, observed+22(%rip)
    movw %es, observed+24(%rip)
    movw %fs, observed+26(%rip)
    movw %gs, observed+28(%rip)
    movw %ss, observed+30(%rip)
    cmpq %rcx, %rcx
    stc
    pushfq
    popq %rax
    movl %eax, observed+16(%rip)
    movabsq $0x8877665544332211, %rax
    movq $0x102, %rdx
    movq $0x103, %rbx
    movq $0x105, %rbp
    movq $0x106, %rsi
    movq $0x107, %rdi
    movq $0x108, %r8
    movq $0x109, %r9
    movq $0x10a, %r10
    movq $0x10b, %r11
    movq $0x10c, %r12
    movq $0x10d, %r13
    movq $0x10e, %r14
    movq $0x10f, %r15
    call *__imp_RtlCaptureContext(%rip)
captured:
    fstp %st(0)
    movdqu 40(%rsp), %xmm15
    ldmxcsr 32(%rsp)
    addq $56, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rdi
    popq %rsi
    popq %rbp
    popq %rbx
    ret
