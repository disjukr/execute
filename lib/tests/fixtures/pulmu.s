# A complete AMD64 PE, including an exception directory. The entry point
# calls a leaf with an interior hot loop. Check the 64-bit result in guest
# code before returning to the ordinary process exit gate.
.text
.globl start
.seh_proc start
start:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    callq sum
    addq $40, %rsp
    retq
.seh_endproc

.p2align 4
.globl sum
.globl answer
.seh_proc sum
sum:
    .seh_endprologue
    xorl %eax, %eax
    movl $32000000, %ecx
loop:
    addq %rcx, %rax
    addq $3, %rax
    decl %ecx
    jne loop
    movabsq $512000112000000, %rdx
    cmpq %rdx, %rax
    jne bad
answer:
    movl $42, %eax
    retq
bad:
    movl $1, %eax
    retq
.seh_endproc
