.text
.globl start
start:
    # Probe the pages of a 28 KiB frame before adjusting RSP.
    movq %rsp, %rax
    movl $7, %edx
frame_probe:
    subq $4096, %rax
    movb $0, (%rax)
    decl %edx
    jne frame_probe
    subq $0x7120, %rsp
    movq $42, (%rsp)
    # Probe another 96 KiB, like a native app entering a larger frame.
    movq %rsp, %rax
    movl $24, %edx
probe:
    subq $4096, %rax
    movb $0, (%rax)
    decl %edx
    jne probe
    cmpq %gs:16, %rax
    jb bad
    movq (%rsp), %rcx
    # NT_TIB.StackLimit and StackBase must cover this frame.
    cmpq %gs:16, %rsp
    jb bad
    cmpq %gs:8, %rsp
    jae bad
    subq $0x28, %rsp
    callq ExitProcess
bad:
    movl $1, %ecx
    subq $0x28, %rsp
    callq ExitProcess

.globl large
large:
    # /STACK:8388608. Verify both the TEB and memory below the old 1 MiB limit.
    movq %gs:8, %rax
    # DeallocationStack gives the bottom of the full reservation.
    subq %gs:0x1478, %rax
    cmpq $0x800000, %rax
    jne bad
    movq %rsp, %rax
    movl $512, %edx
large_probe:
    subq $4096, %rax
    movb $0, (%rax)
    decl %edx
    jne large_probe
    cmpq %gs:16, %rax
    jb bad
    jmp start

.globl overflow
overflow:
    movq %gs:16, %rax
overflow_probe:
    subq $4096, %rax
    movb $0, (%rax)
    jmp overflow_probe

.globl guard
guard:
    # The top guard becomes accessible and StackLimit moves by one page.
    movq %gs:16, %rax
    movb $0, -8(%rax)
    subq $4096, %rax
    cmpq %gs:16, %rax
    jne bad
    # Jumping past the guard into an uncommitted page still faults.
    movq %gs:0x1478, %rax
    movb $0, (%rax)
    movl $1, %ecx
    subq $0x28, %rsp
    callq ExitProcess
