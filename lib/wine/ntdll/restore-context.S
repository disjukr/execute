/* Resume the guest AMD64 CONTEXT produced by Wine's unwind. RSP is the
 * caller's post-return stack pointer. All memory accesses remain guest-side. */
.text
.globl restore_guest_context
restore_guest_context:
    fxrstor64 0x100(%rcx)
    ldmxcsr 0x34(%rcx)
    movq 0x78(%rcx), %rax
    movq 0x88(%rcx), %rdx
    movq 0x90(%rcx), %rbx
    movq 0xa0(%rcx), %rbp
    movq 0xa8(%rcx), %rsi
    movq 0xb0(%rcx), %rdi
    movq 0xb8(%rcx), %r8
    movq 0xc0(%rcx), %r9
    movq 0xc8(%rcx), %r10
    movq 0xd0(%rcx), %r11
    movq 0xd8(%rcx), %r12
    movq 0xe0(%rcx), %r13
    movq 0xe8(%rcx), %r14
    movq 0xf0(%rcx), %r15
    movq 0x98(%rcx), %rsp
    pushq 0xf8(%rcx)
    pushq 0x44(%rcx)
    popfq
    movq 0x80(%rcx), %rcx
    ret
