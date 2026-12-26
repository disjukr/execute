// SPDX-License-Identifier: MIT
// A fixed set of IA-32 decimal operations. Select an operation by
// number and supply EAX, AF and CF. Input never supplies machine code.
#include <stdint.h>
#include <stdio.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#if !defined(__i386__)
#error Compile for 32-bit x86
#endif

#define ADJUST(id, bytes) case id:                                   \
    __asm__ volatile("pushl %2\n\tpopfl\n\t.byte " bytes             \
                     "\n\tpushfl\n\tpopl %1"                         \
                     : "+a"(ax), "=r"(flags)                         \
                     : "r"(seed) : "cc", "memory");                  \
    break

int main(void)
{
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    uint32_t input[3];
    while (fread(input, sizeof(input), 1, stdin) == 1) {
        uint32_t ax = input[1], flags, seed = 0x202 | (input[2] & 0x11);
        switch (input[0]) {
            ADJUST(0, "0x27");
            ADJUST(1, "0x2f");
            ADJUST(2, "0x37");
            ADJUST(3, "0x3f");
            ADJUST(4, "0xd4,1");
            ADJUST(5, "0xd4,10");
            ADJUST(6, "0xd4,13");
            ADJUST(7, "0xd4,255");
            ADJUST(8, "0xd5,0");
            ADJUST(9, "0xd5,1");
            ADJUST(10, "0xd5,10");
            ADJUST(11, "0xd5,13");
            ADJUST(12, "0xd5,255");
            default: return 2;
        }
        const uint32_t mask = input[0] < 2 ? 0xd5 : input[0] < 4 ? 0x11 : 0xc4;
        uint32_t output[] = {ax, flags & mask};
        if (fwrite(output, sizeof(output), 1, stdout) != 1) return 3;
    }
    return ferror(stdin) || fflush(stdout);
}
