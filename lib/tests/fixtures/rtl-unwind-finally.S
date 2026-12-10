.text
.globl start
.seh_proc start
start:
    subq $40,%rsp
    .seh_stackalloc 40
    .seh_endprologue
    movq %rsp,%rcx
    leaq target(%rip),%rdx
    call walk_with_destructor
    nop
    xor %eax,%eax
target:
    movq %rax,%rcx
    call report_unwind
    nop
    addq $40,%rsp
    ret
.seh_endproc
