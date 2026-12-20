/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* The freestanding Clang limits.h defaults to one byte. Use the Windows
 * CRT value from Wine's include/msvcrt/limits.h for conversion buffers. */
#undef MB_LEN_MAX
#define MB_LEN_MAX 5

typedef struct {
    ULONG character;
    USHORT byte, state;
} crt_mbstate;
