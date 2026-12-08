typedef unsigned short WCHAR;
typedef unsigned char BOOLEAN;
typedef struct { unsigned short length, maximum; WCHAR *buffer; } String;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(WCHAR) RtlUpcaseUnicodeChar(WCHAR);
IMPORT(WCHAR) RtlDowncaseUnicodeChar(WCHAR);
IMPORT(unsigned) RtlUpcaseUnicodeString(String *, const String *, BOOLEAN);
IMPORT(unsigned) RtlDowncaseUnicodeString(String *, const String *, BOOLEAN);
IMPORT(void) RtlFreeUnicodeString(String *);
IMPORT(BOOLEAN) RtlEqualUnicodeString(const String *, const String *, BOOLEAN);
IMPORT(BOOLEAN) RtlPrefixUnicodeString(const String *, const String *, BOOLEAN);
IMPORT(unsigned) RtlHashUnicodeString(const String *, BOOLEAN, unsigned, unsigned *);
IMPORT(void) ExitProcess(unsigned);

#define BUFFER_OVERFLOW 0x80000005u

void start(void)
{
    if (RtlUpcaseUnicodeChar('z') != 'Z' || RtlDowncaseUnicodeChar('A') != 'a' ||
        RtlUpcaseUnicodeChar(0x00e9) != 0x00c9 || RtlDowncaseUnicodeChar(0x0416) != 0x0436 ||
        RtlUpcaseUnicodeChar(0xd83d) != 0xd83d || RtlDowncaseUnicodeChar(0xd83d) != 0xd83d ||
        RtlUpcaseUnicodeChar(0xac00) != 0xac00 || RtlDowncaseUnicodeChar(0xac00) != 0xac00)
        ExitProcess(1);
    WCHAR lower[] = {0x00e9, 0x03b4, 0x0436, 0, 'm'};
    WCHAR upper[] = {0x00c9, 0x0394, 0x0416, 0, 'M', 0xac00};
    WCHAR storage[6] = {'!', '!', '!', '!', '!', '!'};
    String a = {sizeof(lower), sizeof(lower), lower};
    String b = {sizeof(lower), sizeof(upper), upper};
    String out = {2, sizeof(lower) - 2, storage};
    if (RtlUpcaseUnicodeString(&out, &a, 0) != BUFFER_OVERFLOW ||
        out.length != 2 || storage[0] != '!') ExitProcess(2);
    out.maximum = sizeof(storage);
    if (RtlUpcaseUnicodeString(&out, &a, 0) || out.length != a.length ||
        out.maximum != sizeof(storage) || out.buffer != storage || storage[5] != '!' ||
        !RtlEqualUnicodeString(&out, &b, 0)) ExitProcess(3);

    String allocated = {0};
    if (RtlDowncaseUnicodeString(&allocated, &b, 1) || !allocated.buffer ||
        allocated.buffer == b.buffer || allocated.maximum != a.length ||
        !RtlEqualUnicodeString(&allocated, &a, 0)) ExitProcess(4);
    RtlFreeUnicodeString(&allocated);
    if (allocated.buffer || allocated.length || allocated.maximum) ExitProcess(5);

    unsigned hashA, hashB;
    if (!RtlEqualUnicodeString(&a, &b, 1) || RtlEqualUnicodeString(&a, &b, 0) ||
        RtlHashUnicodeString(&a, 1, 0, &hashA) || RtlHashUnicodeString(&b, 0, 0, &hashB) ||
        hashA != hashB) ExitProcess(6);
    b.length = sizeof(upper);
    if (!RtlPrefixUnicodeString(&a, &b, 1) || RtlPrefixUnicodeString(&a, &b, 0) ||
        RtlPrefixUnicodeString(&b, &a, 1)) ExitProcess(7);

    if (RtlDowncaseUnicodeString(&out, &out, 0) ||
        !RtlEqualUnicodeString(&out, &a, 0) || storage[5] != '!') ExitProcess(8);
    ExitProcess(42);
}
