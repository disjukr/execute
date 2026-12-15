#include <windows.h>

/* Keep both register files live across the hot loop, including the transition
 * from decoded execution to a shared WebAssembly block in a browser worker. */
static __attribute__((noinline)) void check_math(unsigned iterations)
{
    const ULONGLONG step = 0xfffd000700050003ULL;
    ULONGLONG packed;
    const float initial[4] = {1.0f, -2.0f, 3.0f, -4.0f};
    const float half = 0.5f;
    float lanes[4];
    unsigned count = iterations;
    int x87;
    __asm__ volatile (
        "pxor %%mm0, %%mm0\n\t"
        "movq %4, %%mm1\n\t"
        "movups %5, %%xmm0\n\t"
        "movss %6, %%xmm1\n\t"
        "1: paddw %%mm1, %%mm0\n\t"
        "addss %%xmm1, %%xmm0\n\t"
        "decl %0\n\t"
        "jnz 1b\n\t"
        "movq %%mm0, %1\n\t"
        "emms\n\t"
        "movups %%xmm0, %2\n\t"
        "fld1\n\tfld1\n\tfaddp\n\tfistpl %3"
        : "+&r"(count), "=m"(packed), "=m"(lanes), "=m"(x87)
        : "m"(step), "m"(initial), "m"(half)
        : "cc", "mm0", "mm1", "xmm0", "xmm1", "st", "st(1)");
    for (unsigned i = 0; i < 4; i++)
        if ((WORD)(packed >> (16*i)) != (WORD)((WORD)(step >> (16*i)) * iterations))
            ExitProcess(10+i);
    if (lanes[0] != 1.0f + 0.5f * iterations || lanes[1] != -2.0f ||
        lanes[2] != 3.0f || lanes[3] != -4.0f) ExitProcess(20);
    if (x87 != 2) ExitProcess(21);
}

void start(void)
{
    check_math(7);
    check_math(500003);
    Sleep(1);
    check_math(100003);
    ExitProcess(42);
}
