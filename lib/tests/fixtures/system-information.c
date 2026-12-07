#include <stdint.h>
#ifdef BUILD_NATIVE_NTDLL
__declspec(dllexport) unsigned NtQuerySystemInformation(unsigned kind, void *buffer, unsigned size, unsigned *length)
{
    /* Deliberately not a guest implementation. The loader must bind the service. */
    return 0xc0000002;
}
/* This is never executed natively. It verifies the emulator recognizes the
 * exported entry by its code and PC, not its Windows service number. */
__declspec(dllexport) __attribute__((naked)) unsigned NtQueryInformationProcess(
    void *process, unsigned kind, void *buffer, unsigned size, unsigned *length)
{
    __asm__ volatile("movq %rcx,%r10\n\tmovl $0x12345678,%eax\n\tsyscall\n\tret");
}
#else
__declspec(dllimport) unsigned NtQueryInformationProcess(
    void *process, unsigned kind, void *buffer, unsigned size, unsigned *length);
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
    unsigned cookie=0, second=0;
    void *current = (void *)-1;
    if (NtQueryInformationProcess(current,36,&cookie,4,&required) ||
        required != 4 || !cookie ||
        NtQueryInformationProcess(current,36,&second,4,0) ||
        cookie != second) return 5;
    if (NtQueryInformationProcess((void *)1,36,&cookie,4,0) != 0xc0000008) return 6;
    if (NtQueryInformationProcess(current,36,&cookie,3,&required) != 0xc0000004 ||
        required != 4) return 7;
    if (NtQueryInformationProcess(current,36,(void *)0x7ffe0000,4,0) != 0xc0000005) return 8;
    if (NtQueryInformationProcess(current,255,&cookie,4,0) != 0xc0000003) return 9;
    return 42;
}
#endif
