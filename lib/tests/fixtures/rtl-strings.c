typedef unsigned short WCHAR;
typedef struct { unsigned short length, maximum; void *buffer; } String;
__declspec(dllimport) void __stdcall RtlInitAnsiString(String *, const char *);
__declspec(dllimport) unsigned __stdcall RtlInitAnsiStringEx(String *, const char *);
__declspec(dllimport) void __stdcall RtlInitUnicodeString(String *, const WCHAR *);
__declspec(dllimport) unsigned __stdcall RtlInitUnicodeStringEx(String *, const WCHAR *);
__declspec(dllimport) void __stdcall RtlFreeAnsiString(String *);
__declspec(dllimport) void __stdcall RtlFreeUnicodeString(String *);
__declspec(dllimport) unsigned __stdcall RtlAnsiStringToUnicodeString(String *, const String *, unsigned char);
__declspec(dllimport) unsigned __stdcall RtlUnicodeStringToAnsiString(String *, const String *, unsigned char);
__declspec(dllimport) unsigned char __stdcall RtlCreateUnicodeString(String *, const WCHAR *);
__declspec(dllimport) unsigned char __stdcall RtlCreateUnicodeStringFromAsciiz(String *, const char *);
__declspec(dllimport) void __stdcall ExitProcess(unsigned);

void start(void)
{
    static const char input[] = "A\xc3\xa9";
    static const WCHAR w[] = {'A', 0xe9, 0};
    String a, b, wide;
    RtlInitAnsiString(&a, input);
    if (a.length != 3 || a.maximum != 4 || a.buffer != input) ExitProcess(1);
    if (RtlInitAnsiStringEx(&b, input) || b.length != a.length || b.maximum != a.maximum) ExitProcess(2);
    RtlInitUnicodeString(&wide, w);
    if (wide.length != 4 || wide.maximum != 6 || wide.buffer != w) ExitProcess(3);
    if (RtlInitUnicodeStringEx(&b, w) || b.length != wide.length || b.maximum != wide.maximum) ExitProcess(4);

    WCHAR caller_buffer[4];
    caller_buffer[3] = 0xabcd;
    b.buffer = caller_buffer;
    b.maximum = 6;
    if (RtlAnsiStringToUnicodeString(&b, &a, 0) || b.length != 4 || caller_buffer[1] != 0xe9 ||
        caller_buffer[2] || caller_buffer[3] != 0xabcd) ExitProcess(5);

    if (RtlUnicodeStringToAnsiString(&b, &wide, 1) || b.length != 3 || b.maximum != 4 ||
        ((unsigned char *)b.buffer)[2] != 0xa9 || ((char *)b.buffer)[3]) ExitProcess(6);
    RtlFreeAnsiString(&b);
    if (b.buffer || b.length || b.maximum) ExitProcess(7);
    if (!RtlCreateUnicodeString(&b, w) || b.buffer == w || b.length != 4) ExitProcess(8);
    RtlFreeUnicodeString(&b);
    if (b.buffer || b.length || b.maximum) ExitProcess(9);
    if (!RtlCreateUnicodeStringFromAsciiz(&b, input) || b.length != 4 || ((WCHAR *)b.buffer)[1] != 0xe9) ExitProcess(10);
    RtlFreeUnicodeString(&b);
    ExitProcess(42);
}
