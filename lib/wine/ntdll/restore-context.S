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

/* Match Wine's AMD64 KiUserExceptionDispatcher. RtlUnwindEx must traverse
 * the dispatcher itself to reach the interrupted frame on a target unwind.
 * The first four CONTEXT home slots are the call's shadow space. */
.globl ExecuteDispatchMemoryFault
.seh_proc ExecuteDispatchMemoryFault
ExecuteDispatchMemoryFault:
    .seh_pushframe
    .seh_stackalloc 0x590
    .seh_savereg %rbx,0x90
    .seh_savereg %rbp,0xa0
    .seh_savereg %rsi,0xa8
    .seh_savereg %rdi,0xb0
    .seh_savereg %r12,0xd8
    .seh_savereg %r13,0xe0
    .seh_savereg %r14,0xe8
    .seh_savereg %r15,0xf0
    .seh_endprologue
    fxsave64 0x100(%rsp)
    cld
    movq %rsp,%rdx
    leaq 0x4f0(%rsp),%rcx
    call execute_dispatch_guest_raise
    int3
.globl ExecuteUnhandledMemoryFault
ExecuteUnhandledMemoryFault:
    ud2
.seh_endproc
