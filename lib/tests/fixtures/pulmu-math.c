// Exercise both common and exceptional paths. Compare the binary64
// result including signed zero without asking a guest CRT to print it.
__declspec(dllimport) double floor(double);
__declspec(dllimport) double modf(double, double *);
int _fltused;

typedef union { double value; unsigned long long bits; } binary64;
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
    for (unsigned i = 0; i < 250000; ++i) {
        const unsigned j = (i & 15) == 15 ? ((i >> 4) & 15) : (i & 3);
        const double x = values[j].x;
        double integer;
        if (!same(floor(x),values[j].down)) return 100+j;
        if (!same(modf(x,&integer),values[j].fraction)) return 120+j;
        if (!same(integer,values[j].integral)) return 140+j;
    }
    return 42;
}
