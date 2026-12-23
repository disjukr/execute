/* SPDX-License-Identifier: MIT */
// Exercise non-inline DLL entries with dynamic compilation disabled as
// well. Check the first and last occurrence on both sides of a page.
#define IMPORT __declspec(dllimport)
#include <stddef.h>
IMPORT void *memchr(const void *, int, size_t);
IMPORT char *strchr(const char *, int);
IMPORT char *strrchr(const char *, int);
IMPORT size_t strnlen(const char *, size_t);
IMPORT unsigned short *wcschr(const unsigned short *, unsigned short);
IMPORT unsigned short *wcsrchr(const unsigned short *, unsigned short);
IMPORT size_t wcsnlen(const unsigned short *, size_t);

static _Alignas(4096) char bytes[8192];
static _Alignas(4096) unsigned short words[4096];

int start(void) {
    char *s = bytes + 4096 - 64;
    unsigned short *w = words + 2048 - 64;
    for (unsigned i = 0; i < 128; ++i) {
        s[i] = 'a';
        w[i] = 0xac00;
    }
    s[66] = 0;
    s[69] = 'b';
    w[66] = 0;
    w[69] = 0xac01;
    for (size_t i = 0; i < 128; ++i) {
        if (memchr(s, 'b', i) != (i > 69 ? s+69 : NULL)) return 5;
        if (strnlen(s,i) != (i < 66 ? i : 66)) return 6;
        if (wcsnlen(w,i) != (i < 66 ? i : 66)) return 7;
    }
    if (wcschr(w,0xac01) != NULL || wcschr(w,0) != w+66) return 8;
    s[66] = s[69] = 'a';
    w[66] = 0xac00;
    if (wcschr(w,0xac01) != w+69) return 9;
    w[69] = 0xac00;
    for (unsigned i = 0; i < 50000; ++i) {
        unsigned first = i & 63, last = 127 - first;
        s[first] = s[last] = 'b';
        w[first] = w[last] = 0xac01;
        if (strchr(s,'b') != s + first) return 1;
        if (strrchr(s,'b') != s + last) return 2;
        if (wcsrchr(w,0xac01) != w + last) return 3;
        s[first] = s[last] = 'a';
        w[first] = w[last] = 0xac00;
        if (strchr(s,'b') != 0 || strrchr(s,0) != s + 128 || wcsrchr(w,0) != w + 128) return 4;
    }
    return 42;
}
