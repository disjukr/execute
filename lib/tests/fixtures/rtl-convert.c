typedef unsigned short WCHAR;
typedef unsigned ULONG;
typedef unsigned long long U64;
typedef struct { unsigned short length, maximum; WCHAR *buffer; } String;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(ULONG) RtlCharToInteger(const char *, ULONG, ULONG *);
IMPORT(ULONG) RtlUnicodeStringToInteger(const String *, ULONG, ULONG *);
IMPORT(ULONG) RtlIntegerToChar(ULONG, ULONG, ULONG, char *);
IMPORT(ULONG) RtlIntegerToUnicodeString(ULONG, ULONG, String *);
IMPORT(ULONG) RtlLargeIntegerToChar(const U64 *, ULONG, ULONG, char *);
IMPORT(ULONG) RtlInt64ToUnicodeString(U64, ULONG, String *);
IMPORT(ULONG) RtlUTF8ToUnicodeN(WCHAR *, ULONG, ULONG *, const char *, ULONG);
IMPORT(ULONG) RtlUnicodeToUTF8N(char *, ULONG, ULONG *, const WCHAR *, ULONG);
IMPORT(void) ExitProcess(ULONG);

#define INVALID_PARAMETER 0xc000000du
#define INVALID_PARAMETER_4 0xc00000f2u
#define INVALID_PARAMETER_5 0xc00000f3u
#define ACCESS_VIOLATION 0xc0000005u
#define BUFFER_OVERFLOW 0x80000005u
#define BUFFER_TOO_SMALL 0xc0000023u
#define SOME_NOT_MAPPED 0x107u
#define GUARD 0x12345678u

static int bytes_equal(const char *a, const char *b, ULONG size)
{
    for (ULONG i = 0; i < size; ++i) if (a[i] != b[i]) return 0;
    return 1;
}

void start(void)
{
    ULONG value = GUARD;
    if (RtlCharToInteger(" \t-0x1f!", 0, &value) || value != (ULONG)-31 ||
        RtlCharToInteger("0x1f", 16, &value) || value != 0 ||
        RtlCharToInteger("4294967296", 10, &value) || value != 0) ExitProcess(1);
    value = GUARD;
    if (RtlCharToInteger("103", 3, &value) != INVALID_PARAMETER || value != GUARD ||
        RtlCharToInteger("103", 10, 0) != ACCESS_VIOLATION) ExitProcess(2);

    static WCHAR binary[] = {' ','+','0','b','1','0','1','1','1'};
    String input = {16, sizeof(binary), binary};
    if (RtlUnicodeStringToInteger(&input, 0, &value) || value != 11) ExitProcess(3);
    value = GUARD;
    if (RtlUnicodeStringToInteger(&input, 3, &value) != INVALID_PARAMETER || value != GUARD ||
        RtlUnicodeStringToInteger(&input, 2, 0) != ACCESS_VIOLATION) ExitProcess(4);

    char narrow[23];
    narrow[4] = '!';
    if (RtlIntegerToChar(0xabcd, 16, 4, narrow) ||
        !bytes_equal(narrow, "ABCD", 4) || narrow[4] != '!') ExitProcess(5);
    if (RtlIntegerToChar(0xfabc, 16, 3, narrow) != BUFFER_OVERFLOW ||
        !bytes_equal(narrow, "ABCD", 4) || narrow[4] != '!') ExitProcess(6);
    if (RtlIntegerToChar(0xabcd, 16, 5, narrow) || narrow[4]) ExitProcess(7);

    static const U64 maximum = 0xffffffffffffffffull;
    static const char decimal[] = "18446744073709551615";
    narrow[sizeof(decimal)] = '!';
    if (RtlLargeIntegerToChar(&maximum, 10, sizeof(decimal), narrow) ||
        !bytes_equal(narrow, decimal, sizeof(decimal)) || narrow[sizeof(decimal)] != '!')
        ExitProcess(8);

    WCHAR wide[23];
    wide[0] = '!';
    String output = {0, 4, wide};
    if (RtlIntegerToUnicodeString(12, 10, &output) != BUFFER_OVERFLOW ||
        output.length != 4 || wide[0] != '!') ExitProcess(9);
    output.maximum = 6;
    if (RtlIntegerToUnicodeString(12, 10, &output) || output.length != 4 ||
        wide[0] != '1' || wide[1] != '2' || wide[2]) ExitProcess(10);
    output.maximum = sizeof(wide);
    if (RtlInt64ToUnicodeString(maximum, 10, &output) || output.length != 40)
        ExitProcess(11);
    for (unsigned i = 0; i < sizeof(decimal); ++i)
        if (wide[i] != (WCHAR)decimal[i]) ExitProcess(12);

    static const WCHAR text[] = {'A',0xe9,0xd83d,0xde80,0,'Z'};
    static const char utf8[] = {'A',0xc3,0xa9,0xf0,0x9f,0x9a,0x80,0,'Z'};
    ULONG size = GUARD;
    if (RtlUnicodeToUTF8N(0, 0, &size, text, sizeof(text)) || size != sizeof(utf8) ||
        RtlUTF8ToUnicodeN(0, 0, &size, utf8, sizeof(utf8)) || size != sizeof(text))
        ExitProcess(13);
    wide[6] = '!';
    narrow[9] = '!';
    if (RtlUTF8ToUnicodeN(wide, sizeof(text), &size, utf8, sizeof(utf8)) ||
        size != sizeof(text) || wide[6] != '!' ||
        !bytes_equal((const char *)wide, (const char *)text, sizeof(text))) ExitProcess(14);
    if (RtlUnicodeToUTF8N(narrow, sizeof(utf8), &size, wide, sizeof(text)) ||
        size != sizeof(utf8) || narrow[9] != '!' || !bytes_equal(narrow, utf8, sizeof(utf8)))
        ExitProcess(15);
    narrow[3] = '!';
    wide[2] = '!';
    if (RtlUnicodeToUTF8N(narrow, 6, &size, text, sizeof(text)) != BUFFER_TOO_SMALL ||
        size != 3 || !bytes_equal(narrow, utf8, 3) || narrow[3] != '!' ||
        RtlUTF8ToUnicodeN(wide, 4, &size, utf8, sizeof(utf8)) != BUFFER_TOO_SMALL ||
        size != 4 || wide[0] != 'A' || wide[1] != 0xe9 || wide[2] != '!')
        ExitProcess(16);

    static const WCHAR isolated_surrogate[] = {0xd800};
    static const char bad_utf8[] = {0xff};
    if (RtlUnicodeToUTF8N(narrow, sizeof(narrow), &size, isolated_surrogate, sizeof(isolated_surrogate)) != SOME_NOT_MAPPED ||
        size != 3 || !bytes_equal(narrow, "\xef\xbf\xbd", 3) ||
        RtlUTF8ToUnicodeN(wide, sizeof(wide), &size, bad_utf8, sizeof(bad_utf8)) != SOME_NOT_MAPPED ||
        size != 2 || wide[0] != 0xfffd) ExitProcess(17);
    size = GUARD;
    if (RtlUnicodeToUTF8N(narrow, sizeof(narrow), &size, text, 1) != INVALID_PARAMETER_5 ||
        RtlUTF8ToUnicodeN(wide, sizeof(wide), &size, 0, 0) != INVALID_PARAMETER_4 ||
        RtlUTF8ToUnicodeN(wide, sizeof(wide), 0, utf8, sizeof(utf8)) != INVALID_PARAMETER ||
        size != GUARD) ExitProcess(18);
    ExitProcess(42);
}
