/* SPDX-License-Identifier: MIT */
// Win64 UCRT and the caller must agree on the process heap. Check both
// allocation paths, the payload across a move and the size after growth.
typedef unsigned long long Size;
#define IMPORT __declspec(dllimport)
IMPORT void *GetProcessHeap(void);
IMPORT Size HeapSize(void *, unsigned, const void *);
IMPORT void *malloc(Size);
IMPORT void *calloc(Size, Size);
IMPORT void *realloc(void *, Size);
IMPORT Size _msize(void *);
IMPORT void free(void *);

int start(void) {
    void *heap = GetProcessHeap();
    if (!heap) return 1;
    free(0);
    for (unsigned i = 0; i < 100000; ++i) {
        const unsigned bytes = 32 + (i & 63);
        unsigned char *p = i & 1 ? malloc(bytes) : calloc(bytes, 1);
        if (!p || (!(i & 1) && (p[0] || p[bytes-1]))) return 2;
        if (!i && HeapSize(heap, 0, p) != bytes) return 3;
        p[0] = (unsigned char)i;
        p[bytes-1] = 42;
        p = realloc(p, bytes + 32);
        if (!p || p[0] != (unsigned char)i || p[bytes-1] != 42) return 4;
        if (_msize(p) != bytes + 32) return 5;
        free(p);
    }
    return 42;
}
