typedef unsigned long ULONG;
typedef unsigned short WCHAR;
__declspec(dllimport) long __stdcall RtlMultiByteToUnicodeN(WCHAR *, ULONG, ULONG *, const char *, ULONG);
__declspec(dllimport) long __stdcall RtlMultiByteToUnicodeSize(ULONG *, const char *, ULONG);
__declspec(dllimport) long __stdcall RtlUnicodeToMultiByteN(char *, ULONG, ULONG *, const WCHAR *, ULONG);
__declspec(dllimport) long __stdcall RtlUnicodeToMultiByteSize(ULONG *, const WCHAR *, ULONG);
__declspec(dllimport) void __stdcall ExitProcess(unsigned);

void start(void)
{
    /* The unconfigured Wine NTDLL uses CP_UTF8; include a surrogate pair. */
    static const char bytes[] = "A\xc3\xa9\xf0\x9f\x98\x80";
    static const WCHAR utf16[] = {'A', 0xe9, 0xd83d, 0xde00};
    WCHAR wide[5];
    char encoded[8];
    ULONG count;
    wide[4] = 0xbeef;
    encoded[7] = 0x5a;
    if (RtlMultiByteToUnicodeSize(&count, bytes, 7) || count != 8) ExitProcess(1);
    if (RtlMultiByteToUnicodeN(wide, 8, &count, bytes, 7) || count != 8) ExitProcess(2);
    for (unsigned i = 0; i < 4; i++) if (wide[i] != utf16[i]) ExitProcess(3);
    if (wide[4] != 0xbeef) ExitProcess(4);
    if (RtlUnicodeToMultiByteSize(&count, wide, 8) || count != 7) ExitProcess(5);
    if (RtlUnicodeToMultiByteN(encoded, 7, &count, wide, 8) || count != 7) ExitProcess(6);
    for (unsigned i = 0; i < 7; i++) if (encoded[i] != bytes[i]) ExitProcess(7);
    if (encoded[7] != 0x5a) ExitProcess(8);
    if (RtlMultiByteToUnicodeN(wide, 2, 0, bytes, 1) || wide[0] != 'A') ExitProcess(9);
    ExitProcess(42);
}
