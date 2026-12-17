/* Wine signal_i386.c and compiler-rt helpers for the 32-bit font engine. */
#define __ASM_GLOBAL_FUNC(name,code) __asm__(".text\n.globl _" #name "\n_" #name ":\n\t" code "\n");
#include "stack32.inc"
#include "udivmoddi4.c"
#include "udivdi3.c"
#include "divdi3.c"
