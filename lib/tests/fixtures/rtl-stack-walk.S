.text
.globl collect_frames
.globl outer_return
.globl middle_return
.globl inner_return
.globl direct_return
.seh_proc collect_frames
collect_frames:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    call middle
outer_return:
    movl %eax, %eax
    addq $40, %rsp
    ret
.seh_endproc

.seh_proc middle
middle:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    call inner
middle_return:
    movl %eax, %eax
    addq $40, %rsp
    ret
.seh_endproc

.seh_proc inner
inner:
    subq $56, %rsp
    .seh_stackalloc 56
    .seh_endprologue
    cmpl $1, walk_mode(%rip)
    je direct
    cmpl $2, walk_mode(%rip)
    jne trace
    movq %gs:8, %rax
    movq %rax, 32(%rsp)
    leaq 56(%rsp), %rax /* Do not let the walker read this frame's return slot. */
    movq %rax, %gs:8
trace:
    call *__imp_RtlCaptureStackBackTrace(%rip)
inner_return:
    cmpl $2, walk_mode(%rip)
    jne finished
    movq 32(%rsp), %rcx
    movq %rcx, %gs:8
    jmp finished
direct:
    movl %ecx, %eax
    movq %r8, %rcx
    movl %eax, %r8d
    call *__imp_RtlWalkFrameChain(%rip)
direct_return:
    movl %eax, %eax
finished:
    addq $56, %rsp
    ret
.seh_endproc
