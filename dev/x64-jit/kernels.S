.intel_syntax noprefix
.text
// Each record starts with a length byte. Both emulators get exactly
// the same bytes placed at the end of a 4 KiB page so falling through
// after the final JNZ returns to the caller without a guest syscall.
.macro startcase
.byte 9f-1f
1:
.endm
.macro endcase
dec ecx
jnz 1b
9:
.endm

startcase
imul rax, rax, 1664525
add rax, 1013904223
xor rax, rdx
endcase

startcase
test cl, 1
jz 2f
xor rax, rdx
2:
add rax, rcx
endcase

startcase
mov r8d, ecx
and r8d, 511
add rax, qword ptr [rdi + r8*8]
xor rax, rdx
endcase

startcase
mov r8d, ecx
and r8d, 511
lea r9, [rdx+rcx]
mov qword ptr [rdi + r8*8], r9
add rax, qword ptr [rdi + r8*8]
endcase

startcase
addsd xmm0, xmm1
addsd xmm0, xmm2
endcase

startcase
paddq xmm0, xmm1
pxor xmm0, xmm2
pshufd xmm0, xmm0, 0x4e
endcase

startcase
mulps xmm0, xmm1
addps xmm0, xmm2
endcase
