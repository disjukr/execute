.text
.globl start
start:
    # A legal 28 KiB frame used to land a write in the Wine-data guard.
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
    subq %gs:16, %rax
    cmpq $0x800000, %rax
    jne bad
    movq %rsp, %rax
    movl $512, %edx
large_probe:
    subq $4096, %rax
    movb $0, (%rax)
    decl %edx
    jne large_probe
    jmp start

.globl guard
guard:
    # The page below StackLimit must still reject writes.
    movq %gs:16, %rax
    movb $0, -8(%rax)
    movl $1, %ecx
    subq $0x28, %rsp
    callq ExitProcess
