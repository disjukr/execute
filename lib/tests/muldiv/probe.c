/* Authored AMD64 caller; expected values captured from native Windows, not the guest implementation. */
#include <stdint.h>

__declspec(dllimport) int __stdcall MulDiv(int, int, int);
__declspec(dllimport) uint32_t __stdcall GetLastError(void);
__declspec(dllimport) void __stdcall SetLastError(uint32_t);
__declspec(dllimport) _Noreturn void __stdcall ExitProcess(uint32_t);

static const struct { int a, b, divisor, expected; } samples[] = {
    {3, 1, 2, 2},
    {-3, 1, 2, -2},
    {3, 1, -2, -2},
    {-3, 1, -2, 2},
    {-7, 1, 3, -2},
    {-8, 1, 3, -3},
    {1, 1, 3, 0},
    {-1, 1, 2, -1},
    {0, INT32_MAX, -1, 0},
    {32, 144, 96, 48},
    {32, 120, 96, 40},
    {INT32_MAX, 2, 2, INT32_MAX},
    {INT32_MAX, 2, 1, -1},
    {-2147483647, 2, 1, -1},
    {INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX},
    {INT32_MAX, 1, 0, -1},
    {INT32_MIN, 1, 1, -1},
    {INT32_MIN, 1, -1, -1},
    {INT32_MIN, 1, 2, -1},
    {INT32_MIN, 1, -2, -1},
    {INT32_MIN, -1, 1, -1},
    {INT32_MIN, 3, INT32_MIN, -1},
    {INT32_MIN, -3, INT32_MIN, -1},
    {INT32_MIN, INT32_MIN, INT32_MIN, -1},
    {0, 1, INT32_MIN, 0},
    {INT32_MAX, INT32_MAX, INT32_MIN, -2147483646},
    {INT32_MIN, INT32_MIN, INT32_MAX, -1},
    {INT32_MIN, INT32_MIN, 0, -1},
    {INT32_MAX, 2, -2, -2147483647},
    {INT32_MIN, 3, 2, -1},
    {INT32_MIN, 2, 3, -1},
    {INT32_MIN, 3, -2, -1},
    {INT32_MIN, 2, -3, -1},
    {INT32_MAX, INT32_MAX, -2147483647, -2147483647},
    {INT32_MAX, -1, INT32_MIN, 1},
    {INT32_MAX, 1, INT32_MIN, -1},
    {1, INT32_MIN, 2, -1},
    {1, INT32_MIN, -2, -1},
    {-1, INT32_MIN, 2, -1},
    {2, INT32_MIN, INT32_MAX, -1},
    {2, INT32_MIN, INT32_MIN, -1},
    {0, INT32_MIN, 1, 0},
    {INT32_MIN, 0, 1, 0},
    {0, INT32_MIN, INT32_MIN, 0},
    {INT32_MIN, 0, INT32_MIN, 0},
    {0, 0, INT32_MIN, 0},
    {0, 0, 0, -1},
    {1, 1, INT32_MIN, 0},
    {-1, 1, INT32_MIN, 0},
    {1073741824, 1, INT32_MIN, -1},
    {-1073741824, 1, INT32_MIN, 1},
    {1073741823, 1, INT32_MIN, 0},
    {-1073741823, 1, INT32_MIN, 0},
    {INT32_MAX, 2, INT32_MIN, -2},
    {INT32_MAX, 3, 2, -1},
    {INT32_MAX, 1, 1, INT32_MAX},
    {-2147483647, 1, 1, -2147483647},
    {INT32_MAX, 2, -1, -1},
};

void start(void)
{
    unsigned int i;
    for (i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i)
    {
        uint32_t sentinel = 0x4a110000u + i;
        SetLastError(sentinel);
        int result = MulDiv(samples[i].a, samples[i].b, samples[i].divisor);
        uint32_t error = GetLastError();
        if (result != samples[i].expected) ExitProcess(100 + i);
        if (error != sentinel) ExitProcess(170 + i);
    }
    ExitProcess(42);
}
