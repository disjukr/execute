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

/* The browser's shared JIT uses kwemu helpers for x87, next to compiled
 * SIMD and integer ops. Keep a live integer address and a live vector across
 * each call, including an x87 memory operand with a non-zero displacement. */
static __attribute__((noinline)) void check_mixed(unsigned count)
{
    const float data[]={7.0f,0.5f};
    float value,vector[4];
    unsigned left=count;
    __asm__ volatile (
        "fldz\n\t"
        "movss 4(%3), %%xmm0\n\t"
        "xorps %%xmm1, %%xmm1\n\t"
        "1: addss %%xmm0, %%xmm1\n\t"
        "fadds 4(%3)\n\t"
        "decl %0\n\t"
        "jnz 1b\n\t"
        "fstps %1\n\t"
        "movups %%xmm1, %2"
        : "+&r"(left), "=m"(value), "=m"(vector)
        : "r"(data)
        : "cc", "xmm0", "xmm1", "st", "memory");
    if (value!=0.5f*count || vector[0]!=value || vector[1] || vector[2] || vector[3]) ExitProcess(22);
}

/* Enough generic instructions to exhaust the spare slots in a shared
 * block. Both cached and packed operands must keep the scale, index and
 * displacement. FNSTENV records the address of the last data operand. */
static __attribute__((noinline)) void check_operands(unsigned index)
{
    const float data[]={4,6,2,3};
    float sum;
    DWORD environment[7];
    __asm__ volatile (
        "fldz\n\t"
        ".rept 40\n\t"
        "fadds 4(%2,%3,4)\n\t"
        ".endr\n\t"
        "fnstenv %1\n\t"
        "fstps %0"
        : "=m"(sum), "=m"(environment)
        : "r"(data), "r"(index)
        : "st", "memory");
    if (sum!=40*data[index+1] || environment[5]!=(DWORD)&data[index+1]) ExitProcess(23);
}

void start(void)
{
    check_operands(1);
    check_math(7);
    check_math(500003);
    check_mixed(250007);
    Sleep(1);
    check_operands(2);
    check_mixed(100003);
    check_math(100003);
    ExitProcess(42);
}
