#include <stdint.h>

__declspec(dllimport) void ExitProcess(unsigned code);
__declspec(dllimport) unsigned NtProtectVirtualMemory(void *, void **, uint64_t *, unsigned, unsigned *);

void start(void)
{
    const volatile uint8_t *shared = (const volatile uint8_t *)0x7ffe0000;
    /* UserModeGlobalLogger[1]: the first access seen in native Windows DLLs. */
    if (*(const volatile uint16_t *)(shared + 0x382) != 0) ExitProcess(1);
    if (*(const volatile uint16_t *)(shared + 0x26a) != 9 ||
        *(const volatile uint32_t *)(shared + 0x3c0) == 0 ||
        *(const volatile uint16_t *)(shared + 0x30) != 'C') ExitProcess(2);
    /* Native ntdll uses this field as the divisor for its spin budget. */
    if (*(const volatile uint16_t *)(shared + 0x2d6) != 10) ExitProcess(4);
    void *page = (void *)shared;
    uint64_t size = 4096;
    unsigned old;
    if (!NtProtectVirtualMemory((void *)-1, &page, &size, 4, &old) ||
        !NtProtectVirtualMemory((void *)-1, &page, &size, 0x20, &old) ||
        !NtProtectVirtualMemory((void *)-1, &page, &size, 8, &old)) ExitProcess(3);
    ExitProcess(42);
}

void write_page(void)
{
    *(volatile uint16_t *)0x7ffe0382 = 1;
    ExitProcess(1);
}
