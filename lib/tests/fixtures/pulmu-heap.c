/* SPDX-License-Identifier: MIT */
// Exercise the four Win64 arguments, guest memory and the return value
// of the embedded heap services, including a possible move on realloc.
typedef unsigned long long Size;
#define IMPORT __declspec(dllimport)
IMPORT void *GetProcessHeap(void);
IMPORT void *RtlAllocateHeap(void *, unsigned, Size);
IMPORT void *RtlReAllocateHeap(void *, unsigned, void *, Size);
IMPORT Size RtlSizeHeap(void *, unsigned, void *);
IMPORT unsigned char RtlFreeHeap(void *, unsigned, void *);

int start(void) {
    void *heap = GetProcessHeap();
    if (!heap) return 1;
    for (unsigned i = 0; i < 100000; ++i) {
        const unsigned bytes = 32 + (i & 63);
        unsigned char *p = RtlAllocateHeap(heap, 8, bytes);
        if (!p || p[0] || p[bytes-1]) return 2;
        p[0] = (unsigned char)i;
        p[bytes-1] = 42;
        p = RtlReAllocateHeap(heap, 8, p, bytes + 32);
        if (!p || p[0] != (unsigned char)i || p[bytes-1] != 42 || p[bytes+31]) return 3;
        if (RtlSizeHeap(heap, 0, p) != bytes + 32) return 4;
        if (!RtlFreeHeap(heap, 0, p)) return 5;
    }
    return 42;
}
