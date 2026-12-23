/* SPDX-License-Identifier: MIT */
// Exercise both common and exceptional paths. Compare the binary64
// result including signed zero without asking a guest CRT to print it.
__declspec(dllimport) double floor(double);
__declspec(dllimport) double modf(double, double *);
__declspec(dllimport) double copysign(double, double);
__declspec(dllimport) float copysignf(float, float);
__declspec(dllimport) short _dsign(double);
__declspec(dllimport) short _fdsign(float);
int _fltused;

typedef union { double value; unsigned long long bits; } binary64;
typedef union { float value; unsigned bits; } binary32;
static int same(double x, double y) {
    return (binary64){.value=x}.bits == (binary64){.value=y}.bits;
}

static const struct { double x, down, integral, fraction; } values[] = {
    {42.75,42,42,0.75}, {-20.25,-21,-20,-0.25},
    {1234.125,1234,1234,0.125}, {-32765.875,-32766,-32765,-0.875},
    {0.0,0.0,0.0,0.0}, {-0.0,-0.0,-0.0,-0.0},
    {0.5,0.0,0.0,0.5}, {-0.5,-1,-0.0,-0.5},
    {0x1p52,0x1p52,0x1p52,0.0}, {-0x1p52,-0x1p52,-0x1p52,-0.0},
    {0x1.fffffffffffffp51,0x1p52-1,0x1p52-1,0.5},
    {-0x1.fffffffffffffp51,-0x1p52,1-0x1p52,-0.5},
    {0x1p-1074,0.0,0.0,0x1p-1074}, {-0x1p-1074,-1,-0.0,-0x1p-1074},
    {__builtin_inf(),__builtin_inf(),__builtin_inf(),0.0},
    {-__builtin_inf(),-__builtin_inf(),-__builtin_inf(),-0.0},
};

int start(void) {
    // Test the raw sign bit including payloads that cannot be compared.
    static const unsigned long long magnitude[] = {
        0, 1, 0x3ff0000000000000ull, 0x7ff0000000000000ull, 0x7ff8000000000123ull,
    };
    static const unsigned single[] = {0,1,0x3f800000u,0x7f800000u,0x7fc00123u};
    for (unsigned n = 0; n < 250000; ++n) {
        const unsigned i = n % 10;
        const unsigned sign = i & 1;
        const binary64 d = {.bits=magnitude[i/2] | ((unsigned long long)sign << 63)};
        const binary32 f = {.bits=single[i/2] | (sign << 31)};
        if ((unsigned short)_dsign(d.value) != (sign << 15)) return 160+i;
        if ((unsigned short)_fdsign(f.value) != (sign << 15)) return 170+i;
        // The UCRT reads sign masks from its own .rdata. Check the
        // relocated loads and both signs, including NaN payload bits.
        const unsigned other = (i/2+1)%5;
        const binary64 donor = {.bits=magnitude[other] | ((unsigned long long)!sign << 63)};
        const binary32 donorf = {.bits=single[other] | ((unsigned)!sign << 31)};
        if ((binary64){.value=copysign(d.value,donor.value)}.bits != (d.bits ^ (1ull << 63))) return 180+i;
        if ((binary32){.value=copysignf(f.value,donorf.value)}.bits != (f.bits ^ (1u << 31))) return 190+i;
        const unsigned j = (n & 15) == 15 ? ((n >> 4) & 15) : (n & 3);
        const double x = values[j].x;
        double integer;
        if (!same(floor(x),values[j].down)) return 100+j;
        if (!same(modf(x,&integer),values[j].fraction)) return 120+j;
        if (!same(integer,values[j].integral)) return 140+j;
    }
    return 42;
}
