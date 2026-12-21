#include <stdint.h>

__declspec(dllimport) void ExitProcess(unsigned code);
__declspec(dllimport) unsigned NtProtectVirtualMemory(void *, void **, uint64_t *, unsigned, unsigned *);
struct version_info {
    uint32_t size,major,minor,build,platform;
    uint16_t text[128],pack_major,pack_minor,suite;
    uint8_t product_type,reserved;
};
__declspec(dllimport) unsigned RtlGetVersion(struct version_info *);
__declspec(dllimport) unsigned RtlGetSuiteMask(void);
__declspec(dllimport) unsigned NtQuerySystemTime(uint64_t *);

static uint64_t read_time(const volatile uint8_t *field)
{
    const volatile uint32_t *words=(const volatile uint32_t *)field;
    uint32_t high,low;
    do {
        high=words[1];
        low=words[0];
    } while (high!=words[2]);
    return ((uint64_t)high<<32)|low;
}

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
    struct version_info info;
    info.size=sizeof(info);
    if (RtlGetVersion(&info) || !info.major || !info.build ||
        *(const volatile uint32_t *)(shared+0x260)!=info.build ||
        *(const volatile uint32_t *)(shared+0x26c)!=info.major ||
        *(const volatile uint32_t *)(shared+0x270)!=info.minor ||
        *(const volatile uint32_t *)(shared+0x264)!=info.product_type || shared[0x268]!=1)
        ExitProcess(5);
    if (RtlGetSuiteMask()!=(info.suite|0x10) ||
        *(const volatile uint32_t *)(shared+0x2d0)!=RtlGetSuiteMask()) ExitProcess(6);
    const uint32_t multiplier=*(const volatile uint32_t *)(shared+4);
    const uint64_t initial=read_time(shared+0x320);
    uint64_t utc;
    if (!multiplier || !read_time(shared+0x14) || NtQuerySystemTime(&utc) ||
        read_time(shared+0x14)<utc) ExitProcess(7);
    /* A busy guest that reads the shared page without calling a timing
     * function must still see the clock advance at execution yields. */
    for (volatile unsigned i=0;i<500000 && read_time(shared+0x320)==initial;i++);
    const uint64_t ticks=read_time(shared+0x320);
    if (ticks<=initial || (ticks*multiplier>>24)!=read_time(shared+8)/10000)
        ExitProcess(8);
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
