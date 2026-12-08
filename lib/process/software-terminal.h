/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef EXECUTE_SOFTWARE_TERMINAL_H
#define EXECUTE_SOFTWARE_TERMINAL_H
/* All addresses are in the current guest, not host/worker-native pointers. */
struct execute_exception_record64 {
    uint32_t code, flags;
    uint64_t chained, address;
    uint32_t argument_count, padding;
    uint64_t arguments[15];
};
struct execute_exception_pointers64 { uint64_t record, context; };
struct execute_exception_origin64 {
    uint8_t home[0x30];
    uint32_t flags;
    uint8_t to_rcx[0x80-0x34];
    uint64_t rcx;
    uint8_t to_rsp[0x98-0x88];
    uint64_t rsp;
    uint8_t to_rip[0xf8-0xa0];
    uint64_t rip;
};
_Static_assert(sizeof(struct execute_exception_record64)==0x98, "x64 exception record");
_Static_assert(sizeof(struct execute_exception_pointers64)==16, "x64 exception pointers");
_Static_assert(sizeof(struct execute_exception_origin64)==0x100, "x64 context origin");
#endif
