// SPDX-License-Identifier: MIT
// Optional x86-64 reference for the SSE regression tests. Input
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

// Capture the six arithmetic flags in the first two result bytes.
// LAHF captures SF:ZF:AF:PF:CF and SETO records OF without changing them.
#define COMPARE(instruction) do { \
    unsigned flags; \
    __asm__ volatile( \
        "stmxcsr %[saved]\n\t" \
        "ldmxcsr %[control]\n\t" \
        "movups %[a], %%xmm0\n\t" \
        "movups %[b], %%xmm1\n\t" \
        instruction " %%xmm1, %%xmm0\n\t" \
        "lahf\n\t" \
        "seto %%al\n\t" \
        "stmxcsr %[status]\n\t" \
        "ldmxcsr %[saved]\n\t" \
        : [saved] "=&m"(saved), "=a"(flags), [status] "=m"(out.status) \
        : [control] "m"(in.control), [a] "m"(in.a), [b] "m"(in.b) \
        : "xmm0", "xmm1", "cc", "memory"); \
    out.value[0]=(flags>>8)&0xd5; \
    out.value[1]=(flags&1)<<3; \
} while (0)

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
        if (in.op>=10) out=(struct response){0};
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
        case 10: COMPARE("comiss"); break;
        case 11: COMPARE("ucomiss"); break;
        case 12: COMPARE("comisd"); break;
        case 13: COMPARE("ucomisd"); break;
        case 14: RUN("cvtsd2ss"); break;
        case 15: RUN("cvtpd2ps"); break;
        default: return 1;
        }
        if (fwrite(&out,1,sizeof(out),stdout)!=sizeof(out)) return 1;
    }
    return ferror(stdin) || fflush(stdout)!=0;
}
