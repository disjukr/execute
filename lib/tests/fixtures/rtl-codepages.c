#include "rtl-codepage-data.h"

typedef unsigned short WCHAR;
typedef unsigned short USHORT;
typedef unsigned char BYTE;
typedef unsigned ULONG;
typedef struct {
    USHORT code_page, max_char_size, default_char, unicode_default, trans_default,
           trans_unicode_default, dbcs;
    BYTE lead[12];
    const USHORT *mb;
    const void *wide;
    const USHORT *ranges, *offsets;
} CodePage;
typedef struct { CodePage oem, ansi; const USHORT *upper, *lower; } Nls;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(void) RtlInitCodePageTable(const USHORT *, CodePage *);
IMPORT(void) RtlInitNlsTables(const USHORT *, const USHORT *, const USHORT *, Nls *);
IMPORT(ULONG) RtlCustomCPToUnicodeN(const CodePage *, WCHAR *, ULONG, ULONG *, const BYTE *, ULONG);
IMPORT(ULONG) RtlUnicodeToCustomCPN(const CodePage *, BYTE *, ULONG, ULONG *, const WCHAR *, ULONG);
IMPORT(ULONG) RtlUpcaseUnicodeToCustomCPN(const CodePage *, BYTE *, ULONG, ULONG *, const WCHAR *, ULONG);
IMPORT(ULONG) RtlMultiByteToUnicodeN(WCHAR *, ULONG, ULONG *, const BYTE *, ULONG);
IMPORT(void) ExitProcess(ULONG);

void start(void)
{
    CodePage explicit_1252, utf8;
    static const USHORT utf8_header[] = {0, 65001};
    RtlInitCodePageTable(codepage_1252, &explicit_1252);
    RtlInitCodePageTable(utf8_header, &utf8);
    if (explicit_1252.code_page != 1252 || explicit_1252.max_char_size != 1 ||
        explicit_1252.dbcs || explicit_1252.offsets || !explicit_1252.mb || !explicit_1252.wide ||
        utf8.code_page != 65001 || utf8.max_char_size != 4 || utf8.mb || utf8.wide)
        ExitProcess(1);

    Nls tables;
    RtlInitNlsTables(codepage_1252, codepage_932, ordinal_case, &tables);
    if (tables.ansi.code_page != explicit_1252.code_page || tables.ansi.mb != explicit_1252.mb ||
        tables.ansi.wide != explicit_1252.wide || tables.oem.code_page != 932 ||
        tables.oem.max_char_size != 2 || !tables.oem.dbcs || !tables.oem.offsets ||
        tables.upper != ordinal_case + 2 || tables.lower != ordinal_case + 2 + ordinal_case[1])
        ExitProcess(2);

    static const BYTE western[] = {0xe9, 0, 0x80};
    WCHAR wide[5] = {'!', '!', '!', '!', '!'};
    BYTE bytes[6] = {'!', '!', '!', '!', '!', '!'};
    ULONG n;
    if (RtlCustomCPToUnicodeN(&tables.ansi, wide, sizeof(wide), &n, western, sizeof(western)) ||
        n != 6 || wide[0] != 0xe9 || wide[1] || wide[2] != 0x20ac || wide[3] != '!')
        ExitProcess(3);
    if (RtlUnicodeToCustomCPN(&tables.ansi, bytes, sizeof(bytes), &n, wide, 6) ||
        n != 3 || bytes[0] != 0xe9 || bytes[1] || bytes[2] != 0x80 || bytes[3] != '!')
        ExitProcess(4);
    if (RtlUpcaseUnicodeToCustomCPN(&tables.ansi, bytes, 1, &n, wide, 6) || n != 1 ||
        bytes[0] != 0xc9 || bytes[1] || bytes[2] != 0x80) ExitProcess(5);
    static const WCHAR unmapped[] = {0x4e2d};
    if (RtlUnicodeToCustomCPN(&tables.ansi, bytes, 1, 0, unmapped, sizeof(unmapped)) ||
        bytes[0] != '?') ExitProcess(6);

    static const BYTE japanese[] = {'a', 0x82, 0xa0, 0};
    if (RtlCustomCPToUnicodeN(&tables.oem, wide, sizeof(wide), &n, japanese, sizeof(japanese)) ||
        n != 6 || wide[0] != 'a' || wide[1] != 0x3042 || wide[2] || wide[3] != '!')
        ExitProcess(7);
    if (RtlUnicodeToCustomCPN(&tables.oem, bytes, 2, &n, wide, 6) ||
        n != 1 || bytes[0] != 'a' || bytes[1] || bytes[2] != 0x80)
        ExitProcess(8);
    if (RtlUnicodeToCustomCPN(&tables.oem, bytes, sizeof(bytes), &n, wide, 6) ||
        n != sizeof(japanese) || bytes[0] != 'a' || bytes[1] != 0x82 || bytes[2] != 0xa0 ||
        bytes[3] || bytes[4] != '!') ExitProcess(9);
    if (RtlUpcaseUnicodeToCustomCPN(&tables.oem, bytes, sizeof(bytes), &n, wide, 6) ||
        n != sizeof(japanese) || bytes[0] != 'A' || bytes[1] != 0x82 || bytes[2] != 0xa0 ||
        bytes[3] || bytes[4] != '!') ExitProcess(10);
    /* Building and using private tables must not replace the process's
     * existing UTF-8 ANSI profile. */
    static const BYTE utf8_input[] = {0xc3, 0xa9};
    if (RtlMultiByteToUnicodeN(wide, sizeof(wide), &n, utf8_input, sizeof(utf8_input)) ||
        n != 2 || wide[0] != 0xe9) ExitProcess(11);
    ExitProcess(42);
}
