/* SPDX-License-Identifier: MIT */
// Win64 calls into the packaged CRT. Vary the terminator and the first
// differing byte across a page boundary without relying on the C compiler's
// builtins or on any startup code from the host CRT.
typedef unsigned long long Size;
#define IMPORT __declspec(dllimport)
IMPORT Size strlen(const char *);
IMPORT Size wcslen(const unsigned short *);
IMPORT int strcmp(const char *, const char *);
IMPORT int wcscmp(const unsigned short *, const unsigned short *);
IMPORT int memcmp(const void *, const void *, Size);

static _Alignas(4096) char page[8192];
static _Alignas(4096) unsigned short words[4096];
static char other[129];
static unsigned short wide[129];

int start(void) {
    char *a = page + 4096 - 64;
    unsigned short *w = words + 2048 - 64;
    for (unsigned i = 0; i < 128; ++i) {
        a[i] = other[i] = (char)0x80;
        w[i] = wide[i] = 0xac00;
    }
    for (unsigned i = 0; i < 50000; ++i) {
        const unsigned n = i & 127;
        a[n] = other[n] = 0;
        w[n] = wide[n] = 0;
        if (strlen(a) != n || wcslen(w) != n) return 1;
        if (strcmp(a, other) != 0 || wcscmp(w, wide) != 0 || memcmp(a, other, n+1) != 0) return 2;
        other[n] = (char)0x80;
        wide[n] = 0xac00;
        if (strcmp(a, other) >= 0 || wcscmp(w, wide) >= 0 || memcmp(other, a, n+1) <= 0) return 3;
        a[n] = (char)0x80;
        w[n] = 0xac00;
    }
    return 42;
}
