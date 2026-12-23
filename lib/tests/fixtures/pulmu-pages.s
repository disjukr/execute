# SPDX-License-Identifier: MIT
# A byte-order comparison with the CMP encoding split across RX pages.
# Verify both directions and the return path on every iteration.
.text
.globl start
.seh_proc start
start:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    movl $2000000, %r8d
    movl $1, %r9d
    movl $256, %r10d
    movl $1, %r11d
loop:
    movl %r9d, %eax
    movl %r10d, %ecx
    callq compare
    cmpl %r11d, %eax
    jne fail
    xchgl %r10d, %r9d
    negl %r11d
    decl %r8d
    jne loop
    movl $42, %eax
    jmp done
fail:
    movl $1, %eax
done:
    addq $40, %rsp
    retq
.seh_endproc

.p2align 12, 0xcc
.fill 4088, 1, 0xcc
compare:
    bswapq %rax
    bswapq %rcx
    cmpq %rcx, %rax
# Give the interior continuation its own unwind extent. If the dispatcher
# falls back to kwemu here, compiling the continuation by itself must not
# also mark the out-of-line return below.
.seh_proc continuation
continuation:
    .seh_endprologue
    sbbl %eax, %eax
    sbbl $-1, %eax
    jz equal
    retq
.seh_endproc

# Untaken arm on a different 64-byte chunk of the continuation page.
# The second-page guard cannot depend on kwemu executing this arm first.
.fill 128, 1, 0xcc
equal:
    xorl %eax, %eax
    retq
