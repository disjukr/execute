/* SPDX-License-Identifier: MIT */
// Leave out dllimport deliberately. The linker emits a memory-indirect
// import thunk for this ordinary external function call.
unsigned long long strlen(const char *);

static char text[64];
int start(void) {
    for (unsigned i=0; i<64; ++i) text[i] = 'x';
    for (unsigned i=0; i<1000000; ++i) {
        unsigned n = (i * 17) & 63;
        text[n] = 0;
        if (strlen(text) != n) return 1;
        text[n] = 'x';
    }
    return 42;
}
