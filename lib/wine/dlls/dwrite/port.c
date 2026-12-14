#include <windows.h>
#include <stdlib.h>
#include <math.h>

const GUID IID_IUnknown = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};

int abs(int x) { return __builtin_abs(x); }
double fabs(double x) { return __builtin_fabs(x); }
float fabsf(float x) { return __builtin_fabsf(x); }
USHORT WINAPI RtlUshortByteSwap(USHORT a) { return __builtin_bswap16(a); }
ULONG WINAPI RtlUlongByteSwap(ULONG a) { return __builtin_bswap32(a); }

WCHAR *wcscpy(WCHAR *dst, const WCHAR *src)
{
    memcpy(dst, src, (wcslen(src) + 1) * sizeof(*src));
    return dst;
}

WCHAR *wcscat(WCHAR *dst, const WCHAR *src)
{
    wcscpy(dst + wcslen(dst), src);
    return dst;
}

WCHAR *dwcopy(WCHAR *dst, const WCHAR *src, int capacity)
{
    if (capacity > 0)
    {
        size_t length = wcsnlen(src, capacity - 1);
        memcpy(dst, src, length * sizeof(*src));
        dst[length] = 0;
    }
    return dst;
}

/* Both formatted strings in Wine font.c consist of a fixed prefix and
 * a nonnegative decimal integer (weight or ANSI code page). */
int dwformat(WCHAR *dst, size_t size, const WCHAR *format, unsigned value)
{
    WCHAR digits[10];
    size_t prefix = 0, count = 0;
    while (format[prefix] && format[prefix] != '%') ++prefix;
    if (!format[prefix] || (format[prefix+1] != 'd' && format[prefix+1] != 'u') ||
            format[prefix+2]) return -1;
    do
    {
        digits[count++] = L'0' + value % 10;
        value /= 10;
    } while (value);
    if (prefix + count >= size) return -1;
    memcpy(dst, format, prefix * sizeof(*dst));
    while (count) dst[prefix++] = digits[--count];
    dst[prefix] = 0;
    return prefix;
}
