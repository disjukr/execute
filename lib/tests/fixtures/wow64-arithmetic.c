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

/* Keep a live integer address and vector across the x87 arithmetic,
 * including an x87 memory operand with a non-zero displacement. */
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

static BYTE pages[8192] __attribute__((aligned(4096)));

/* Keep nearby operands in the same loop. FNSTENV must record the actual
 * operand, even if the JIT checked a whole range at once. Run the same
 * code across two pages, including a split load and a split store. */
static __attribute__((noinline)) void check_x87_range(unsigned offset, unsigned count)
{
    const float in[]={3,5,7,2};
    BYTE *p=pages+offset;
    DWORD env[7];
    float stored[2];
    __builtin_memcpy(p,in,sizeof(in));
    __asm__ volatile (
        "1: flds 8(%2)\n\t"
        "fmuls 12(%2)\n\t"
        "fadds (%2)\n\t"
        "fsts 16(%2)\n\t"
        "fsubs 4(%2)\n\t"
        "fstps 20(%2)\n\t"
        "decl %0\n\t"
        "jnz 1b\n\t"
        "fnstenv %1"
        : "+&r"(count), "=m"(env) : "r"(p) : "st","cc","memory");
    __builtin_memcpy(stored,p+16,sizeof(stored));
    if (stored[0]!=17 || stored[1]!=12 || env[5]!=(DWORD)(p+20)) ExitProcess(36);
}

/* A repeated group can keep single-precision values in Wasm locals.
 * Warm it with PE set. Vary control and data at the same hot PC so a
 * guard failure has to restart before the first load. Both rounding
 * steps, the final comparison and the popped registers are observable. */
static __attribute__((noinline)) void single_group(unsigned count,WORD control,
    DWORD x,DWORD y,DWORD twice,DWORD expected,WORD flags,unsigned offset,BOOL sticky)
{
    DWORD env[7],result;
    DWORD save[128] __attribute__((aligned(16)));
    DWORD three=3;
    BYTE *p=pages+offset;
    __builtin_memcpy(p,&x,4);
    __builtin_memcpy(p+4,&y,4);
    __builtin_memcpy(p+8,&twice,4);
    __asm__ volatile ("fninit\n\tfldcw %0" : : "m"(control) : "memory");
    if (sticky) __asm__ volatile ("fld1\n\tfidivl %0\n\tfstp %%st(0)"
                                 : : "m"(three) : "st","memory");
    __asm__ volatile (
        "1: flds (%3)\n\t"
        "fadds 4(%3)\n\t"
        "fadds 4(%3)\n\t"
        "flds 8(%3)\n\t"
        "fmulp\n\t"
        "fstps 12(%3)\n\t"
        "flds 12(%3)\n\t"
        "flds 8(%3)\n\t"
        "fcompp\n\t"
        "decl %0\n\t"
        "jnz 1b\n\t"
        "fxsave %1\n\t"
        "fnstenv %2\n\t"
        "fninit"
        : "+&r"(count),"=m"(save),"=m"(env) : "r"(p)
        : "cc","st","st(1)","memory");
    __builtin_memcpy(&result,p+12,4);
    if (result!=expected || (env[1]&0x7f7f)!=flags || (WORD)env[2]!=0xffff ||
        env[5]!=(DWORD)(p+8)) ExitProcess(37);
    if (twice==0x40000000 && (save[8+6*4] || save[8+6*4+1]!=0x80000000 ||
        (WORD)save[8+6*4+2]!=0x4000)) ExitProcess(38);
}

/* ST(0) is live across the first store. The next expression changes
 * that register, compares without popping and keeps both results. With
 * the second input below, converting the live value prematurely loses
 * the entire difference from one. */
static __attribute__((noinline,aligned(256))) void live_single(unsigned count,
    ULONGLONG input,DWORD difference,DWORD sum)
{
    WORD control=0x007f;
    DWORD three=3,env[7],output[5]={0};
    __asm__ volatile (
        "fninit\n\t"
        "fldcw %3\n\t"
        "fld1\n\tfidivl %4\n\tfstp %%st(0)\n\t"
        "1: fldl %2\n\t"
        "fld1\n\t"
        "fsubr %%st(1),%%st\n\t"
        "fstps (%5)\n\t"
        "fld1\n\t"
        "fld1\n\t"
        "faddp %%st,%%st(2)\n\t"
        "fcom %%st(1)\n\t"
        "fnstsw 4(%5)\n\t"
        "fsts 8(%5)\n\t"
        "fstps 12(%5)\n\t"
        "fstps 16(%5)\n\t"
        "decl %0\n\t"
        "jnz 1b\n\t"
        "fnstenv %1\n\t"
        "fninit"
        : "+&r"(count),"=m"(env) : "m"(input),"m"(control),"m"(three),"r"(output)
        : "cc","st","st(1)","st(2)","memory");
    if (output[0]!=difference || (output[1]&0x7f00)!=0x3100 ||
        output[2]!=0x3f800000 || output[3]!=output[2] || output[4]!=sum ||
        (WORD)env[2]!=0xffff || (env[1]&0x3800) || env[5]!=(DWORD)(output+4))
        ExitProcess(39);
}

/* The first store only needs masked exceptions. The subsequent arithmetic
 * also needs PC=24, round-to-nearest and sticky PE. All the loads below
 * read earlier stores, including the one that can cross a page boundary. */
static __attribute__((noinline,aligned(256))) void consecutive_groups(unsigned count,
    WORD control,BOOL sticky,DWORD rounded,unsigned offset)
{
    DWORD three=3,env[7],inputs[]={0x3f800000,0x33800000,0x40000000},out[4];
    DWORD save[128] __attribute__((aligned(16)));
    BYTE *p=pages+offset;
    __asm__ volatile ("fninit\n\tfldcw %0" : : "m"(control) : "memory");
    if (sticky) __asm__ volatile ("fld1\n\tfidivl %0\n\tfstp %%st(0)"
                                 : : "m"(three) : "st","memory");
    __asm__ volatile (
        "1: flds (%3)\n\tfstps (%4)\n\t"
        "flds (%4)\n\tfadds 4(%3)\n\tfstps 4(%4)\n\t"
        "flds 4(%4)\n\tflds 8(%3)\n\tfmulp\n\tfstps 8(%4)\n\t"
        "flds 8(%4)\n\tfchs\n\tfstps 12(%4)\n\t"
        "decl %0\n\tjnz 1b\n\t"
        "fxsave %1\n\tfnstenv %2\n\tfninit"
        : "+&r"(count),"=m"(save),"=m"(env) : "r"(inputs),"r"(p)
        : "cc","st","st(1)","memory");
    __builtin_memcpy(out,p,sizeof(out));
    if (out[0]!=inputs[0] || out[1]!=rounded || out[2]!=rounded+0x800000 ||
        out[3]!=(out[2]^0x80000000) || (env[1]&0x3a3f)!=0x20 ||
        (WORD)env[2]!=0xffff || env[5]!=(DWORD)(p+12)) ExitProcess(48);
    if (save[8+6*4] || save[8+6*4+1]!=0x80000000 || (WORD)save[8+6*4+2]!=0x4000 ||
        save[8+7*4] || save[8+7*4+1]!=(out[2]<<8|0x80000000) ||
        (WORD)save[8+7*4+2]!=0xc000) ExitProcess(49);
}

/* All eight stack slots are occupied at the peak. Preserve the deepest
 * popped value even though the very next expression needs just one slot.
 * The last comparison only uses registers and must leave FDP unchanged. */
static __attribute__((noinline,aligned(256))) void deep_groups(unsigned count,unsigned offset)
{
    DWORD three=3,env[7],save[128] __attribute__((aligned(16)));
    WORD control=0x007f;
    float out[2],in=128;
    BYTE *p=pages+offset;
    __asm__ volatile (
        "fninit\n\tfldcw %3\n\tfld1\n\tfidivl %4\n\tfstp %%st(0)\n\t"
        "1: .rept 7\n\tfld1\n\t.endr\n\t"
        "flds %5\n\t.rept 7\n\tfaddp\n\t.endr\n\tfstps (%6)\n\t"
        "flds (%6)\n\tfchs\n\tfstps 4(%6)\n\t"
        "fldz\n\tfld1\n\tfcompp\n\tdecl %0\n\tjnz 1b\n\t"
        "fxsave %1\n\tfnstenv %2\n\tfninit"
        : "+&r"(count),"=m"(save),"=m"(env)
        : "m"(control),"m"(three),"m"(in),"r"(p)
        : "cc","st","st(1)","st(2)","st(3)","st(4)","st(5)","st(6)","st(7)","memory");
    __builtin_memcpy(out,p,sizeof(out));
    if (out[0]!=135 || out[1]!=-135 || (env[1]&0x7f3f)!=0x20 ||
        (WORD)env[2]!=0xffff || env[5]!=(DWORD)(p+4) ||
        save[8] || save[9]!=0x80000000 || (WORD)save[10]!=0x4006) ExitProcess(50);
}

/* Keep the same sites hot with changing values, precision and rounding.
 * The integer instruction leaves ST(0) live at the start of FADD. */
static __attribute__((noinline,aligned(256))) void short_groups(unsigned count,WORD control,
    DWORD value,WORD condition,ULONGLONG input,DWORD result)
{
    DWORD three=3,half_ulp=0x33800000,out=0,env[7],save[128] __attribute__((aligned(16)));
    WORD status;
    __asm__ volatile (
        "fninit\n\tfldcw %5\n\tfld1\n\tfidivl %6\n\tfstp %%st(0)\n\t"
        "1: flds %7\n\tftst\n\tfnstsw %1\n\tfstp %%st(0)\n\t"
        "fldl %8\n\tdecl %0\n\tfadds %9\n\tfstps %2\n\tjnz 1b\n\t"
        "fxsave %3\n\tfnstenv %4\n\tfninit"
        : "+&r"(count),"=m"(status),"=m"(out),"=m"(save),"=m"(env)
        : "m"(control),"m"(three),"m"(value),"m"(input),"m"(half_ulp)
        : "cc","st","memory");
    if ((status&0x7d00)!=(0x3800|condition) || out!=result ||
        (WORD)env[2]!=0xffff || (env[1]&0x3820)!=0x20 ||
        save[8+7*4] || save[9+7*4]!=(0x80000000u|((result&0x7fffffu)<<8)) ||
        (WORD)save[10+7*4]!=0x3fff) ExitProcess(51);
}

/* The binary64 seed of FSQRT must not determine the last bits or C1.
 * Store the full extended results before testing all precision controls. */
static __attribute__((noinline)) void exact_roots(WORD control, ULONGLONG root, WORD up_root,
                                                  ULONGLONG third, WORD up_third)
{
    struct { ULONGLONG sig; WORD exp; } __attribute__((packed)) a,b;
    WORD rs,ds;
    DWORD two=2,three=3;
    __asm__ volatile (
        "fninit\n\tfldcw %4\n\t"
        "fildl %5\n\tfsqrt\n\tfnstsw %0\n\tfstpt %1\n\t"
        "fnclex\n\tfld1\n\tfidivl %6\n\tfnstsw %2\n\tfstpt %3\n\tfninit"
        : "=m"(rs),"=m"(a),"=m"(ds),"=m"(b)
        : "m"(control),"m"(two),"m"(three)
        : "st","memory");
    if (a.exp!=0x3fff || a.sig!=root || (rs&0x23f)!=(0x20|up_root)) ExitProcess(52);
    if (b.exp!=0x3ffd || b.sig!=third || (ds&0x23f)!=(0x20|up_third)) ExitProcess(53);
}

/* Warm the same single-precision groups with both FDIV directions and
 * FSQRT. Guard failures must replay with the original TOP, flags and FDP. */
static __attribute__((noinline,aligned(256))) void quotient_groups(unsigned count, WORD control,
    DWORD a, DWORD b, DWORD quotient, DWORD reciprocal, DWORD root, WORD exceptions)
{
    DWORD three=3,results[4],env[7];
    __asm__ volatile (
        "fninit\n\tfldcw %3\n\tfld1\n\tfidivl %4\n\tfstp %%st(0)\n\t"
        "1: flds %5\n\tfdivs %6\n\tfstps (%2)\n\t"
        "flds %5\n\tfdivrs %6\n\tfstps 4(%2)\n\t"
        "flds %6\n\tflds %5\n\tfdivp\n\tfstps 8(%2)\n\t"
        "flds %5\n\tfsqrt\n\tfstps 12(%2)\n\t"
        "decl %0\n\tjnz 1b\n\tfnstenv %1\n\tfninit"
        : "+&r"(count),"=m"(env)
        : "r"(results),"m"(control),"m"(three),"m"(a),"m"(b)
        : "cc","memory","st","st(1)");
    if (results[0]!=quotient || results[1]!=reciprocal || results[2]!=quotient) ExitProcess(54);
    if (results[3]!=root || (env[1]&0x383f)!=(0x20|exceptions) ||
        (WORD)env[2]!=0xffff || env[5]!=(DWORD)(results+3)) ExitProcess(55);
}

/* FILD must preserve a unit beyond the last consecutive binary32 integer.
 * Exercise both register stores with inputs on each side of that boundary. */
static __attribute__((noinline,aligned(256))) void integer_groups(unsigned count,
    LONG input,DWORD base,DWORD expected,DWORD doubled)
{
    WORD control=0x007f;
    DWORD three=3,results[3],env[7];
    __asm__ volatile (
        "fninit\n\tfldcw %3\n\tfld1\n\tfidivl %4\n\tfstp %%st(0)\n\t"
        "1: fildl %5\n\tfsubs %6\n\tfstps (%2)\n\t"
        "fld1\n\tfildl %5\n\tfstp %%st(1)\n\tfsubs %6\n\tfstps 4(%2)\n\t"
        "fld1\n\tfildl %5\n\tfsubs %6\n\tfst %%st(1)\n\tfaddp\n\tfstps 8(%2)\n\t"
        "decl %0\n\tjnz 1b\n\tfnstenv %1\n\tfninit"
        : "+&r"(count),"=m"(env)
        : "r"(results),"m"(control),"m"(three),"m"(input),"m"(base)
        : "cc","memory","st","st(1)");
    if (results[0]!=expected || results[1]!=expected || results[2]!=doubled) ExitProcess(56);
    if ((env[1]&0x3a3f)!=0x20 || (WORD)env[2]!=0xffff ||
        env[5]!=(DWORD)(results+2)) ExitProcess(57);
}

/* A rounded store may carry into the exponent. An exact store at the
 * same site must preserve the sign and leave both PE and C1 clear. */
static __attribute__((noinline,aligned(256))) void narrow_store(unsigned count,
    ULONGLONG bits, WORD control, DWORD expected, WORD flags)
{
    DWORD result;
    WORD status;
    __asm__ volatile (
        "fninit\n\tfldcw %3\n\t"
        "1: fldl %4\n\tfstps %2\n\tfnstsw %%ax\n\tdecl %0\n\tjnz 1b\n\tfninit"
        : "+&r"(count),"=&a"(status),"=m"(result)
        : "m"(control),"m"(bits)
        : "cc","memory","st");
    if (result!=expected || (status&0x3a3f)!=flags) ExitProcess(60);
}

/* The status word is observable before FSTP clears C1. The large gap in
 * the first pair would be lost by adding the operands directly in f64. */
static __attribute__((noinline,aligned(256))) void scalar_status(unsigned count)
{
    WORD control=0x007f, flags[7];
    DWORD three=3, out[7];
    const DWORD in[]={0x3f800000,0x12800000,0xbf800000,0x3f800001,0x3fc00000,
        0x40400000,0x40000000,0x40a00000};
    const DWORD expected[]={0x3f800000,0xbf800000,0x3fc00002,0x3f800002,
        0x3eaaaaab,0x3fb504f3,0x400f1bbd};
    const WORD c1[]={0x200,0x200,0x200,0,0x200,0,0x200};
    __asm__ volatile (
        "fninit\n\tfldcw %1\n\tfld1\n\tfidivl %2\n\tfstp %%st(0)\n\t"
        "1: flds (%3)\n\tfsubs 4(%3)\n\tfnstsw (%4)\n\tfstps (%5)\n\t"
        "flds 4(%3)\n\tfadds 8(%3)\n\tfnstsw 2(%4)\n\tfstps 4(%5)\n\t"
        "flds 12(%3)\n\tfmuls 16(%3)\n\tfnstsw 4(%4)\n\tfstps 8(%5)\n\t"
        "flds 12(%3)\n\tfmul %%st(0),%%st\n\tfnstsw 6(%4)\n\tfstps 12(%5)\n\t"
        "flds 20(%3)\n\tfdivrs (%3)\n\tfnstsw 8(%4)\n\tfstps 16(%5)\n\t"
        "flds 24(%3)\n\tfsqrt\n\tfnstsw 10(%4)\n\tfstps 20(%5)\n\t"
        "flds 28(%3)\n\tfsqrt\n\tfnstsw 12(%4)\n\tfstps 24(%5)\n\t"
        "decl %0\n\tjnz 1b\n\tfninit"
        : "+&r"(count)
        : "m"(control),"m"(three),"r"(in),"r"(flags),"r"(out)
        : "cc","memory","st");
    for (unsigned i=0;i<7;i++) {
        if (out[i]!=expected[i]) ExitProcess(58);
        if ((flags[i]&0x3a3f)!=(0x3820|c1[i])) ExitProcess(59);
    }
}

/* A double may have more bits than the single-precision group can keep.
 * Subtract one before storing so a truncated input cannot hide the loss. */
static __attribute__((noinline,aligned(256))) void double_groups(unsigned count,
    ULONGLONG input, ULONGLONG expected)
{
    WORD control=0x007f;
    DWORD three=3,one=0x3f800000,env[7];
    ULONGLONG results[3];
    __asm__ volatile (
        "fninit\n\tfldcw %3\n\tfld1\n\tfidivl %4\n\tfstp %%st(0)\n\t"
        "1: fldl %5\n\tfsubs %6\n\tfstpl (%2)\n\t"
        "fldl %5\n\tfstl 8(%2)\n\tfchs\n\tfstpl 16(%2)\n\t"
        "decl %0\n\tjnz 1b\n\tfnstenv %1\n\tfninit"
        : "+&r"(count),"=m"(env)
        : "r"(results),"m"(control),"m"(three),"m"(input),"m"(one)
        : "cc","memory","st");
    if (results[0]!=expected || results[1]!=input ||
        results[2]!=(input^0x8000000000000000ULL)) ExitProcess(61);
    if ((env[1]&0x3a3f)!=0x20 || (WORD)env[2]!=0xffff ||
        env[5]!=(DWORD)(results+2)) ExitProcess(62);
}

/* FIST, FISTP and FISTTP use the value in the extended register, including
 * fractions below one and the signed 16-bit minimum. */
static __attribute__((noinline,aligned(256))) void integer_stores(unsigned count,
    double x, WORD cw, LONG expected, LONG truncated, WORD flags)
{
    SHORT s;
    LONG d,t;
    LONGLONG q;
    WORD sw;
    __asm__ volatile (
        "fninit\n\tfldcw %6\n\t"
        "1: fldl %7\n\tfists %1\n\tfistl %2\n\tfistpll %3\n\tfnstsw %%ax\n\t"
        "fldl %7\n\tfisttpl %4\n\tdecl %0\n\tjnz 1b\n\tfninit"
        : "+&r"(count),"=m"(s),"=m"(d),"=m"(q),"=m"(t),"=&a"(sw)
        : "m"(cw),"m"(x)
        : "cc","memory","st");
    if (s!=expected || d!=expected || q!=expected || t!=truncated ||
        (sw&0x3a3f)!=flags) ExitProcess(63);
}

static void check_single_groups(void)
{
    integer_stores(61003,1.5,0x037f,2,1,0x220);
    Sleep(2);
    integer_stores(503,-2.5,0x037f,-2,-2,0x20);
    integer_stores(503,-0.5,0x077f,-1,0,0x220);
    integer_stores(503,0.25,0x0b7f,1,0,0x220);
    integer_stores(503,0.75,0x0f7f,0,0,0x20);
    integer_stores(503,-32768.0,0x037f,-32768,-32768,0);
    integer_stores(503,-32767.5,0x037f,-32768,-32767,0x220);
    integer_stores(503,-0.0,0x037f,0,0,0);
    double_groups(61003,0x4000000000000000ULL,0x3ff0000000000000ULL);
    Sleep(2);
    double_groups(503,0x8000000000000000ULL,0xbff0000000000000ULL);
    double_groups(503,0x3ff0000000000001ULL,0x3cb0000000000000ULL);
    double_groups(503,0x3fefffffffffffffULL,0xbca0000000000000ULL);
    scalar_status(61003);
    Sleep(2);
    scalar_status(503);
    narrow_store(61003,0x3ff0000000000000ULL,0x037f,0x3f800000,0);
    Sleep(2);
    narrow_store(503,0x8000000000000000ULL,0x037f,0x80000000,0);
    narrow_store(503,0x3ff0000010000000ULL,0x037f,0x3f800000,0x20);
    narrow_store(503,0x3ff0000030000000ULL,0x037f,0x3f800002,0x220);
    narrow_store(503,0x3fffffffffffffffULL,0x037f,0x40000000,0x220);
    narrow_store(503,0xbff0000010000000ULL,0x077f,0xbf800001,0x220);
    narrow_store(503,0x3ff0000010000000ULL,0x0b7f,0x3f800001,0x220);
    narrow_store(503,0x3ff0000030000000ULL,0x0f7f,0x3f800001,0x20);
    integer_groups(61003,16777215,0x4b800000,0xbf800000,0xc0000000);
    Sleep(2);
    integer_groups(503,16777216,0x4b800000,0,0);
    integer_groups(503,16777217,0x4b800000,0x3f800000,0x40000000);
    integer_groups(503,-16777216,0xcb800000,0,0);
    integer_groups(503,-16777217,0xcb800000,0xbf800000,0xc0000000);
    short_groups(61003,0x007f,0xbf800000,0x0100,0x3ff0000000000000ULL,0x3f800000);
    Sleep(2);
    short_groups(5003,0x007f,0x80000000,0x4000,0x3ff0000000000000ULL,0x3f800000);
    short_groups(331,0x087f,0x3f800000,0,0x3ff0000000000000ULL,0x3f800001);
    short_groups(337,0x007f,0x7fc00000,0x4500,0x3ff0000000400000ULL,0x3f800001);
    deep_groups(61307,128);
    Sleep(2);
    deep_groups(5011,128);
    deep_groups(331,4090);
    consecutive_groups(61003,0x007f,TRUE,0x3f800000,128);
    Sleep(2);
    consecutive_groups(5003,0x007f,TRUE,0x3f800000,128);
    consecutive_groups(321,0x007f,FALSE,0x3f800000,128);
    consecutive_groups(323,0x087f,TRUE,0x3f800001,128);
    consecutive_groups(327,0x007f,TRUE,0x3f800000,4090);
    live_single(62003,0x4000000000000000ULL,0x3f800000,0x40400000); /* 2 */
    Sleep(1);
    live_single(5003,0x4000000000000000ULL,0x3f800000,0x40400000);
    live_single(401,0x3ff0000000400000ULL,0x30800000,0x40000000); /* 1 + 2^-30 */
    single_group(65007,0x007f,0x3f800000,0x33800000,0x40000000,0x40000000,0x4020,64,TRUE);
    Sleep(2);
    single_group(5003,0x007f,0x3f800000,0x33800000,0x40000000,0x40000000,0x4020,64,TRUE);
    single_group(311,0x037f,0x3f800000,0x33800000,0x40000000,0x40000001,0x0120,64,TRUE);
    single_group(313,0x087f,0x3f800000,0x33800000,0x40000000,0x40000002,0x0120,64,TRUE);
    single_group(317,0x007f,0x3f800000,0x33800000,0x40000000,0x40000000,0x4020,64,FALSE);
    single_group(319,0x007f,0x3f800000,0x33800000,0x40000000,0x40000000,0x4020,4090,TRUE);
    single_group(323,0x007f,0x3f800000,0x33800000,0x40000000,0x40000000,0x4020,4083,TRUE);
    single_group(331,0x007f,0x80000000,0x80000000,0x00000000,0x80000000,0x4020,64,TRUE);
    /* A zero product can result from either sign of zero or underflow.
     * Normal and overflowing inputs also use the same warmed site. */
    single_group(333,0x007f,0xbfc00000,0,0,0x80000000,0x4020,64,TRUE);
    single_group(335,0x007f,0,0,0xbf800000,0x80000000,0x0120,64,TRUE);
    single_group(337,0x007f,0x00800000,0,0x00800000,0,0x0030,64,TRUE);
    single_group(339,0x007f,0xff7fffff,0,0x40000000,0xff800000,0x0028,64,TRUE);
}

/* Change the exception mask on the same hot instruction stream. The packed
 * fallback must still be available after the JIT caches the masked operands.
 * Read and write a double across a 4 KiB boundary on both paths. */
static __attribute__((noinline)) void transform(unsigned count,WORD control,unsigned index)
{
    BYTE *cross=pages+4093;
    double src[]={-1,2,7,4},out;
    DWORD env[7];
    __asm__ volatile (
        "fldcw %3\n\t"
        "1: fldl -8(%4,%5,8)\n\t"
        "fmull 24(%4)\n\t"
        "fldl 16(%4)\n\t"
        "fxch %%st(1)\n\t"
        "faddp\n\t"
        "fstpl (%6)\n\t"
        "fldl (%6)\n\t"
        "fstpl %1\n\t"
        "decl %0\n\t"
        "jnz 1b\n\t"
        "fnstenv %2"
        : "+&r"(count), "=m"(out), "=m"(env)
        : "m"(control), "r"(src), "r"(index), "r"(cross)
        : "st", "st(1)", "memory", "cc");
    if (out!=src[index-1]*4+7 || env[5]!=(DWORD)&out || (env[0]&0x3f)!=(control&0x3f))
        ExitProcess(24);
}

static void check_x87_masks(void)
{
    WORD control;
    __asm__ volatile("fnstcw %0" : "=m"(control));
    transform(150001,control|0x3f,2);
    Sleep(1);
    transform(50003,(control|0x3f)&~1u,3);
    transform(70001,control|0x3f,1);
    __asm__ volatile("fldcw %0" : : "m"(control));
}

/* Cache the same FLD/FST/FSTP m32real instructions for every input. The
 * operand crosses pages. Compare bits so the signs of zero and infinity
 * and the payload of a quieted NaN remain observable. */
static __attribute__((noinline)) void transfer32(unsigned count, DWORD input, DWORD expected, WORD status)
{
    BYTE *split=pages+4094;
    DWORD result,env[7];
    __asm__ volatile (
        "fnclex\n\t"
        "1: flds %3\n\t"
        "fchs\n\t"
        "fsts (%4)\n\t"
        "fstps %1\n\t"
        "flds (%4)\n\t"
        "fchs\n\t"
        "fstps %1\n\t"
        "decl %0\n\t"
        "jnz 1b\n\t"
        "fnstenv %2"
        : "+&r"(count), "=m"(result), "=m"(env)
        : "m"(input), "r"(split)
        : "st","memory","cc");
    if (result!=expected || (env[1]&0x3f)!=status || env[5]!=(DWORD)&result) ExitProcess(25);
    DWORD stored;
    __asm__ volatile ("movl (%1),%0" : "=r"(stored) : "r"(split) : "memory");
    if (stored!=(expected^0x80000000u)) ExitProcess(26);
}

static void check_transfer32(void)
{
    transfer32(70001,0x40600000,0x40600000,0);
    Sleep(1);
    transfer32(19001,0x80000000,0x80000000,0);
    transfer32(37,0xff800000,0xff800000,0);
    transfer32(31,1,1,2);
    transfer32(21,0x7fc00123,0x7fc00123,0);
    transfer32(23,0x7f800123,0x7fc00123,1);
    __asm__ volatile ("fnclex");
}

/* A late memory operand uses an index changed in the same block. All
 * address registers must be spilled before entering a group of helpers,
 * and the integer flags from DEC must remain live across the group. */
static __attribute__((noinline)) void check_indexed_run(unsigned rounds)
{
    float a[]={2,3,4,5}, b[]={1,2,-3,-4}, out[4]={0};
    while (rounds--) {
        unsigned i=4;
        __asm__ volatile (
            "1: decl %0\n\t"
            "fld1\n\t"
            "flds (%2,%0,4)\n\t"
            "fmuls (%3,%0,4)\n\t"
            "faddp\n\t"
            "fstps (%1,%0,4)\n\t"
            "jnz 1b"
            : "+&r"(i)
            : "r"(out), "r"(a), "r"(b)
            : "cc", "st", "st(1)", "memory");
        if (i || out[0]!=3 || out[1]!=7 || out[2]!=-11 || out[3]!=-19) ExitProcess(27);
    }
}

/* PC=24 rounds every result before a store. Exercise even and odd ties,
 * exponent carry, cancellation, and the reversed DC/DE subtractions. */
static __attribute__((noinline)) void check_round32(DWORD x,DWORD y,DWORD expected,WORD flags)
{
    DWORD sum;
    WORD status;
    unsigned count=35003;
    __asm__ volatile (
        "fnclex\n\t"
        "1: flds %3\n\t"
        "fadds %4\n\t"
        "fnstsw %%ax\n\t"
        "fstps %2\n\t"
        "decl %0\n\t"
        "jnz 1b"
        : "+&r"(count), "=&a"(status), "=m"(sum)
        : "m"(x), "m"(y)
        : "cc","st","memory");
    if (sum!=expected || (status&0x23f)!=flags) ExitProcess(28);
}

static void check_arithmetic32(void)
{
    WORD saved,control=0x007f;
    __asm__ volatile ("fnstcw %0\n\tfldcw %1" : "=m"(saved) : "m"(control));
    check_round32(0x3f800000,0x33800000,0x3f800000,0x20);
    check_round32(0x3f800001,0x33800000,0x3f800002,0x220);
    check_round32(0x3fffffff,0x33800000,0x40000000,0x220);
    check_round32(0xbf800001,0x3f800001,0,0);
    check_round32(0xbf800000,0x3f800001,0x34000000,0);
    float a=7.0f,b=4.0f,dc,de,mul;
    unsigned count=89003;
    __asm__ volatile (
        "1: flds %4\n\tflds %5\n\t"
        ".byte 0xdc,0xe1\n\t" /* ST(1) = ST(0) - ST(1) */
        "fmul %%st(1),%%st\n\t"
        "fstps %3\n\tfstps %1\n\t"
        "flds %4\n\tflds %5\n\t"
        ".byte 0xde,0xe9\n\t" /* ST(1) = ST(1) - ST(0), pop */
        "fstps %2\n\t"
        "decl %0\n\t"
        "jnz 1b"
        : "+&r"(count), "=m"(dc), "=m"(de), "=m"(mul)
        : "m"(a), "m"(b)
        : "cc","st","st(1)","memory");
    __asm__ volatile ("fnclex\n\tfldcw %0" : : "m"(saved));
    if (dc!=-3 || de!=3 || mul!=-12) ExitProcess(29);
}

/* A run of register-only moves can span several x87 operations. FNSTSW
 * must observe the last compare and only replace the low half of EAX. */
static void check_register_moves(void)
{
    float values[3] = { 3.0f, 1.0f, 2.0f }, out[2];
    DWORD status = 0x7f320000;
    unsigned count = 64007;
    __asm__ volatile (
        "fnclex\n\t"
        "1: flds (%2)\n\t"
        "fld %%st(0)\n\t"
        "fchs\n\t"
        "fxch %%st(1)\n\t"
        "fstps (%3)\n\t"
        "fabs\n\t"
        "fstps 4(%3)\n\t"
        "flds 8(%2)\n\t"
        "flds 4(%2)\n\t"
        "fcompp\n\t"
        "fnstsw %%ax\n\t"
        "decl %0\n\t"
        "jnz 1b"
        : "+&r"(count), "+&a"(status) : "r"(values), "r"(out)
        : "cc", "st", "st(1)", "memory");
    if (out[0]!=3 || out[1]!=3 || (status&0xffff7f7f)!=0x7f320100) ExitProcess(30);
    __asm__ volatile (
        "fld1\n\tfldz\n\tfucomp %%st(1)\n\tftst\n\tfnstsw %%ax\n\tfstp %%st(0)"
        : "+a"(status) : : "st", "st(1)", "memory");
    if ((status&0xffff477f)!=0x7f320000) ExitProcess(31);
}

/* Opposite signs compare unequal even with identical magnitude, except
 * for +0 and -0. Exercise both condition words after compilation. */
static __attribute__((noinline)) void check_signed_compare(unsigned count, DWORD a, DWORD b, WORD expected)
{
    WORD status;
    BYTE flags;
    __asm__ volatile (
        "1: flds %3\n\t"
        "flds %4\n\t"
        "fcom %%st(1)\n\t"
        "fnstsw %1\n\t"
        "fucomip %%st(1)\n\t"
        "lahf\n\t"
        "movb %%ah, %2\n\t"
        "fstp %%st(0)\n\t"
        "decl %0\n\t"
        "jnz 1b"
        : "+&r"(count), "=m"(status), "=m"(flags)
        : "m"(b), "m"(a)
        : "eax", "cc", "st", "st(1)");
    if ((status&0x4500)!=expected || (flags&0x45)!=(expected>>8)) ExitProcess(32);
}

/* Keep the caller's stack balanced through decoded and compiled stdcall
 * returns. The callee pops both arguments, in addition to the return PC. */
static __attribute__((noinline)) void check_callee_pop(unsigned count)
{
    DWORD total, left=count;
    __asm__ volatile (
        "xor %0,%0\n\t"
        "1: push $8\n\t"
        "push $-5\n\t"
        "call 2f\n\t"
        "dec %1\n\t"
        "jnz 1b\n\t"
        "jmp 3f\n\t"
        "2: add 4(%%esp),%0\n\t"
        "add 8(%%esp),%0\n\t"
        "ret $8\n\t"
        "3:"
        : "=&r"(total), "+r"(left) : : "cc", "memory");
    if (total!=count*3) ExitProcess(33);
}

/* Crossing a data page on the store forces a compiled member to hand
 * execution back to the decoder. Resume at the store, with both preceding
 * additions visible, and do not replay either block. */
static __attribute__((noinline,aligned(256))) void check_member_store(unsigned offset, unsigned count)
{
    DWORD total, left=count;
    BYTE *dest=pages+offset;
    __asm__ volatile (
        "xorl %0,%0\n\t"
        "1: addl $7,%0\n\t"
        "jmp 2f\n\t"
        "2: addl $11,%0\n\t"
        "movl %0,(%2)\n\t"
        "decl %1\n\t"
        "jnz 1b"
        : "=&r"(total), "+&r"(left) : "r"(dest) : "cc", "memory");
    DWORD stored;
    __builtin_memcpy(&stored,dest,sizeof(stored));
    if (total!=18*count || stored!=total) ExitProcess(34);
}

/* Enter the inner loop by direct branch. One side exit is taken on
 * every odd iteration. Other iterations take its own back edge. The
 * exit to the caller consumes the arithmetic flags after SUB. */
static __attribute__((noinline,aligned(256))) DWORD side_loop(unsigned left)
{
    DWORD total;
    __asm__ volatile (
        "xorl %0,%0\n\t"
        "1: addl $3,%0\n\t"
        "jmp 2f\n\t"
        "2: addl $5,%0\n\t"
        "subl $1,%1\n\t"
        "jz 4f\n\t"
        "testl $1,%1\n\t"
        "jnz 3f\n\t"
        "addl $7,%0\n\t"
        "jnz 2b\n\t"
        "3: addl $11,%0\n\t"
        "jmp 1b\n\t"
        "4:"
        : "=&r"(total), "+r"(left) : : "cc");
    return total;
}

/* Three direct branch targets on separate code pages. The middle store
 * and following load may also span data pages. A missed translation
 * must resume at the right instruction with the live accumulator. */
static __attribute__((noinline,aligned(4096))) void check_page_chain(unsigned offset, unsigned count)
{
    DWORD total=0,left=count,stored;
    BYTE *dest=pages+offset;
    __asm__ volatile (
        "1: addl $3,%0\n\t"
        "jmp 2f\n\t"
        ".p2align 12\n\t"
        "2: addl $7,%0\n\t"
        "movl %0,(%2)\n\t"
        "jmp 3f\n\t"
        ".p2align 12\n\t"
        "3: movl (%2),%0\n\t"
        "addl $11,%0\n\t"
        "decl %1\n\t"
        "jnz 1b"
        : "+&r"(total), "+&r"(left) : "r"(dest) : "cc","memory");
    __builtin_memcpy(&stored,dest,sizeof(stored));
    if (total!=21*count || stored+11!=total) ExitProcess(43);
}

/* INC/DEC preserve the carry left by the preceding iteration. Exercise
 * both a saved carry bit and a comparison deferred across a branch. */
static __attribute__((noinline)) void check_loop_carry(unsigned count, unsigned carry)
{
    unsigned left=count, total=0, flags;
    __asm__ volatile (
        "btl $0,%3\n\t"
        "1: incl %1\n\t"
        "decl %0\n\t"
        "jnz 1b\n\t"
        "pushfl\n\tpopl %2"
        : "+&r"(left), "+&r"(total), "=r"(flags) : "r"(carry) : "cc");
    if (total!=count || (flags&0x8d5)!=(0x44|carry)) ExitProcess(44);

    /* On the last pass 1 < (1 + carry). INC and DEC must keep that CF. */
    left=count;
    total=0;
    __asm__ volatile (
        "1: cmpl %3,%0\n\t"
        "jmp 2f\n\t"
        "2: incl %1\n\t"
        "decl %0\n\t"
        "jnz 1b\n\t"
        "pushfl\n\tpopl %2"
        : "+&r"(left), "+&r"(total), "=r"(flags) : "r"(carry+1) : "cc");
    if (total!=count || (flags&0x8d5)!=(0x44|carry)) ExitProcess(45);

    /* ADC reads the carry kept by DEC on the back edge. SBB reads
     * the fresh carry across a jump. Each pair maps (0,0) or (-1,1)
     * back to the same (total,CF) and DEC sets the remaining flags. */
    left=count;
    total=0u-carry;
    __asm__ volatile (
        "btl $0,%3\n\t"
        "1: adcl $0,%1\n\t"
        "jmp 2f\n\t"
        "2: sbbl $0,%1\n\t"
        "decl %0\n\t"
        "jnz 1b\n\t"
        "pushfl\n\tpopl %2"
        : "+&r"(left), "+&r"(total), "=r"(flags) : "r"(carry) : "cc");
    if (total!=0u-carry || (flags&0x8d5)!=(0x44|carry)) ExitProcess(121);
}

/* Run the same hot packed operations with PE set, then clear it. Only
 * the last lane can round. Overflow still needs the full exception path. */
static __attribute__((noinline)) void check_packed_precision(
    unsigned count, unsigned csr, unsigned x, unsigned y,
    unsigned expected, unsigned exceptions)
{
    const unsigned one=0x3f800000;
    const unsigned input[]={one,one,one,x}, add[]={0,0,0,y};
    unsigned out[4], saved, after;
    __asm__ volatile (
        "stmxcsr %1\n\t"
        "ldmxcsr %4\n\t"
        "movups %5,%%xmm1\n\t"
        "movups %6,%%xmm2\n\t"
        "1: movaps %%xmm1,%%xmm0\n\t"
        "mulps %%xmm1,%%xmm0\n\t"
        "addps %%xmm2,%%xmm0\n\t"
        "decl %0\n\t"
        "jnz 1b\n\t"
        "movups %%xmm0,%2\n\t"
        "stmxcsr %3\n\t"
        "ldmxcsr %1"
        : "+&r"(count), "=&m"(saved), "=m"(out), "=m"(after)
        : "m"(csr), "m"(input), "m"(add)
        : "cc","xmm0","xmm1","xmm2");
    if (out[0]!=one || out[1]!=one || out[2]!=one || out[3]!=expected) ExitProcess(46);
    if (after!=(csr|exceptions)) ExitProcess(47);
}

/* Warm a region with ordinary segments and run the same load with
 * DS temporarily referring to the thread environment block. The old
 * segment and alignment-check flags are restored before each return. */
static __attribute__((noinline,aligned(256))) DWORD region_read(DWORD count,
    const DWORD *address,DWORD mode)
{
    DWORD sum=0;
    __asm__ volatile (
        "pushfl\n\t"
        "pushl %%ds\n\t"
        "testl $1,%3\n\tjz 1f\n\t"
        "pushl %%fs\n\tpopl %%ds\n\t"
        "1: testl $2,%3\n\tjz 2f\n\t"
        "pushfl\n\torl $0x40000,(%%esp)\n\tpopfl\n\t"
        "2: jmp 3f\n\t.p2align 5\n\t"
        "3: addl (%2),%0\n\t"
        "jmp 4f\n\t.p2align 5\n\t"
        "4: decl %1\n\tjnz 3b\n\t"
        "popl %%ds\n\tpopfl"
        : "+&r"(sum), "+&r"(count) : "r"(address),"r"(mode) : "memory","cc");
    return sum;
}
static void check_segments(void)
{
    DWORD teb,word=7;
    __asm__ volatile ("movl %%fs:0x18,%0" : "=r"(teb));
    if (!teb || region_read(80011,&word,0)!=80011*7) ExitProcess(117);
    Sleep(1);
    if (region_read(101,(const DWORD *)0x18,1)!=101*teb) ExitProcess(118);
    if (region_read(103,&word,2)!=103*7) ExitProcess(119);
    if (region_read(107,&word,0)!=107*7) ExitProcess(120);
}

void start(void)
{
    check_segments();
    check_packed_precision(70001,0x1fa0,0x3f800001,0,0x3f800002,0);
    Sleep(1);
    check_packed_precision(4001,0x1f80,0x3f800000,0,0x3f800000,0);
    check_packed_precision(4001,0x1f80,0x3f800001,0,0x3f800002,0x20);
    check_packed_precision(4001,0x1f80,0x3f800000,0x33800000,0x3f800000,0x20);
    check_packed_precision(4001,0x5fa0,0x3f800000,0x33800000,0x3f800001,0);
    check_packed_precision(4001,0x1fa0,0x7f7fffff,0,0x7f800000,0x08);
    check_loop_carry(70001,1);
    Sleep(1);
    check_loop_carry(4003,0);
    check_loop_carry(4007,1);
    check_page_chain(4092,80000);
    Sleep(1);
    for (unsigned i=4092;i<=4096;i++) check_page_chain(i,4001+i);
    if (side_loop(40000)!=619996) ExitProcess(35);
    Sleep(1);
    if (side_loop(40001)!=620008 || side_loop(40000)!=619996) ExitProcess(36);
    check_member_store(4092,80003);
    Sleep(1);
    check_member_store(4093,3001);
    check_member_store(4094,3001);
    check_member_store(4095,3001);
    check_member_store(4096,3001);
    check_callee_pop(65003);
    check_signed_compare(64007,0xbf800000,0x3f800000,0x0100);
    Sleep(1);
    check_signed_compare(16001,0x3f800000,0xbf800000,0);
    check_signed_compare(16001,0x80000000,0,0x4000);
    check_signed_compare(16001,0,0x80000000,0x4000);
    check_signed_compare(16001,0xc0800000,0x40800000,0x0100);
    check_signed_compare(16001,0xc0800000,0xc0800000,0x4000);
    check_register_moves();
    check_arithmetic32();
    exact_roots(0x007f,0xb504f30000000000ULL,0,0xaaaaab0000000000ULL,0x200);
    exact_roots(0x027f,0xb504f333f9de6800ULL,0x200,0xaaaaaaaaaaaaa800ULL,0);
    exact_roots(0x037f,0xb504f333f9de6484ULL,0,0xaaaaaaaaaaaaaaabULL,0x200);
    exact_roots(0x0b7f,0xb504f333f9de6485ULL,0x200,0xaaaaaaaaaaaaaaabULL,0x200);
    exact_roots(0x0f7f,0xb504f333f9de6484ULL,0,0xaaaaaaaaaaaaaaaaULL,0);
    quotient_groups(62003,0x007f,0x40000000,0x40400000,0x3f2aaaab,0x3fc00000,0x3fb504f3,0);
    Sleep(2);
    quotient_groups(5003,0x007f,0x40000000,0x40400000,0x3f2aaaab,0x3fc00000,0x3fb504f3,0);
    quotient_groups(301,0x087f,0x40000000,0x40400000,0x3f2aaaab,0x3fc00000,0x3fb504f4,0);
    quotient_groups(303,0x007f,0x80000000,0x40000000,0x80000000,0xff800000,0x80000000,4);
    quotient_groups(305,0x007f,0xbf800000,0x40000000,0xbf000000,0xc0000000,0xffc00000,1);
    quotient_groups(307,0x007f,0x00800000,0x7f000000,0,0x7f800000,0x20000000,0x18);
    check_single_groups();
    check_indexed_run(64003);
    check_x87_masks();
    check_x87_range(128,56003);
    Sleep(1);
    check_x87_range(4075,3001);
    check_x87_range(4085,3001);
    check_x87_range(4096,8009);
    check_transfer32();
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
