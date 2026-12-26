// SPDX-License-Identifier: MIT
// Optional x86-64 reference for the packed SSE regression tests. Input
// selects a fixed operation and two raw XMM values. No input is executed.
#include <stdint.h>
#include <stdio.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

struct request {
    uint32_t op, control;
    unsigned char a[16], b[16];
};
struct response {
    uint32_t status;
    unsigned char value[16];
};
_Static_assert(sizeof(struct request)==40 && sizeof(struct response)==20, "packet layout");

#define RUN(instruction) \
    __asm__ volatile( \
        "stmxcsr %[saved]\n\t" \
        "ldmxcsr %[control]\n\t" \
        "movups %[a], %%xmm0\n\t" \
        "movups %[b], %%xmm1\n\t" \
        instruction " %%xmm1, %%xmm0\n\t" \
        "movups %%xmm0, %[value]\n\t" \
        "stmxcsr %[status]\n\t" \
        "ldmxcsr %[saved]\n\t" \
        : [saved] "=&m"(saved), [value] "=m"(out.value), [status] "=m"(out.status) \
        : [control] "m"(in.control), [a] "m"(in.a), [b] "m"(in.b) \
        : "xmm0", "xmm1", "memory")

int main(void)
{
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    struct request in;
    struct response out;
    unsigned saved;
    size_t n;
    while ((n=fread(&in,1,sizeof(in),stdin))) {
        // The CPU test process must never take a floating-point trap.
        if (n!=sizeof(in) || in.control>0xffff || (in.control&0x1f80)!=0x1f80) return 1;
        switch (in.op) {
        case 0: RUN("addps"); break;
        case 1: RUN("subps"); break;
        case 2: RUN("mulps"); break;
        case 3: RUN("divps"); break;
        case 4: RUN("sqrtps"); break;
        case 5: RUN("addpd"); break;
        case 6: RUN("subpd"); break;
        case 7: RUN("mulpd"); break;
        case 8: RUN("divpd"); break;
        case 9: RUN("sqrtpd"); break;
        default: return 1;
        }
        if (fwrite(&out,1,sizeof(out),stdout)!=sizeof(out)) return 1;
    }
    return ferror(stdin) || fflush(stdout)!=0;
}
