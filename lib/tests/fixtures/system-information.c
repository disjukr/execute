#include <stdint.h>
#ifdef BUILD_NATIVE_NTDLL
__declspec(dllexport) unsigned NtQuerySystemInformation(unsigned kind, void *buffer, unsigned size, unsigned *length)
{
    /* Deliberately not a guest implementation. The loader must bind the service. */
    return 0xc0000002;
}
#else
__declspec(dllimport) unsigned ZwQuerySystemInformation(unsigned kind, void *buffer, unsigned size, unsigned *length);
unsigned start(void)
{
    uint32_t info[16] = {0};
    unsigned required = 0;
    if (ZwQuerySystemInformation(0, info, sizeof(info), &required) ||
        required != 64 || info[2] != 4096 || info[6] != 65536 || (info[14] & 255) == 0) return 1;
    if (ZwQuerySystemInformation(0, info, 1, &required) != 0xc0000004 || required != 64) return 2;
    if (ZwQuerySystemInformation(0, (void *)0x7ffe0000, 64, 0) != 0xc0000005) return 3;
    if (ZwQuerySystemInformation(123, info, 64, 0) != 0xc0000003) return 4;
    return 42;
}
#endif
