// Exercise non-inline DLL entries with dynamic compilation disabled as
// well. Check the first and last occurrence on both sides of a page.
#define IMPORT __declspec(dllimport)
IMPORT char *strchr(const char *, int);
IMPORT char *strrchr(const char *, int);
IMPORT unsigned short *wcsrchr(const unsigned short *, unsigned short);

static _Alignas(4096) char bytes[8192];
static _Alignas(4096) unsigned short words[4096];

int start(void) {
    char *s = bytes + 4096 - 64;
    unsigned short *w = words + 2048 - 64;
    for (unsigned i = 0; i < 128; ++i) {
        s[i] = 'a';
        w[i] = 0xac00;
    }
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
