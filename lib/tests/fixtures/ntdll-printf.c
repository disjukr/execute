#include <stdarg.h>
#include <stddef.h>

typedef unsigned short WCHAR;
__declspec(dllimport) int __cdecl _vsnprintf(char *, size_t, const char *, va_list);
__declspec(dllimport) int __cdecl _vsnwprintf(WCHAR *, size_t, const WCHAR *, va_list);
__declspec(dllimport) long __cdecl DbgPrint(const char *, ...);
__declspec(dllimport) long __cdecl DbgPrintEx(unsigned long,unsigned long,const char *, ...);
__declspec(dllimport) long __stdcall vDbgPrintEx(unsigned long,unsigned long,const char *,va_list);
__declspec(dllimport) void __stdcall ExitProcess(unsigned);

static int ansi(char *out, size_t capacity, const char *format, ...)
{
    int result;
    va_list args;
    va_start(args, format);
    result = _vsnprintf(out, capacity, format, args);
    va_end(args);
    return result;
}

static int wide(WCHAR *out, size_t capacity, const WCHAR *format, ...)
{
    int result;
    va_list args;
    va_start(args, format);
    result = _vsnwprintf(out, capacity, format, args);
    va_end(args);
    return result;
}

__declspec(dllimport) long __stdcall vDbgPrintExWithPrefix(const char *,unsigned long,unsigned long,const char *,va_list);

static long debug_print(unsigned long component, unsigned long level, const char *format, ...)
{
    va_list args;
    va_start(args,format);
    long status=component ? vDbgPrintEx(component,level,format,args) :
        vDbgPrintExWithPrefix("100%: ",component,level,format,args);
    va_end(args);
    return status;
}

void start(void)
{
    static const char expected[] = "[   ab]|-7|1122334455667788|\xc3\xa9";
    static const WCHAR nonascii[] = {0xe9, 0};
    static const WCHAR wide_format[] = {'%', 'h', 's', ':', '%', '0', '4', 'd', 0};
    static const WCHAR wide_expected[] = {0xe9, ':', '0', '0', '4', '2', 0};
    char out[64], truncated[5];
    WCHAR wout[16];
    int written = -1;
    if (ansi(out, sizeof(out), "[%*.*s]|%d|%I64x|%ls%n",
        5, 2, "abcd", -7, 0x1122334455667788LL, nonascii, &written) != sizeof(expected) - 1 ||
        written != sizeof(expected) - 1) ExitProcess(1);
    for (unsigned i = 0; i < sizeof(expected); i++) if (out[i] != expected[i]) ExitProcess(2);
    if (wide(wout, 16, wide_format, "\xc3\xa9", 42) != 6) ExitProcess(3);
    for (unsigned i = 0; i < 7; i++) if (wout[i] != wide_expected[i]) ExitProcess(4);
    truncated[4] = '!';
    if (ansi(truncated, 4, "%s", "abcde") != -1) ExitProcess(5);
    if (truncated[0] != 'a' || truncated[3] != 'd' || truncated[4] != '!') ExitProcess(6);
    static const char native[] = "1234567890 1";
    static const char pointer[] = "0000001234567890";
    if (ansi(out, sizeof(out), "%Ix %d", (size_t)0x1234567890ULL, 1) != sizeof(native) - 1)
        ExitProcess(7);
    for (unsigned i = 0; i < sizeof(native); i++) if (out[i] != native[i]) ExitProcess(8);
    if (ansi(out, sizeof(out), "%p", (void *)(size_t)0x1234567890ULL) != sizeof(pointer) - 1)
        ExitProcess(9);
    for (unsigned i = 0; i < sizeof(pointer); i++) if (out[i] != pointer[i]) ExitProcess(10);
    if (ansi(truncated, 4, "%s", "abcd") != 4 || truncated[3] != 'd' || truncated[4] != '!')
        ExitProcess(11);
    static const WCHAR wide_debug[] = {'Z', 0};
    if (DbgPrint("debug %s %d", "hello", -7) ||
        DbgPrintEx(0x4501,31,"[%*.*s]:%I64x:%ls",5,2,"sample",0x1122334455667788LL,wide_debug) ||
        debug_print(9,0x10000004,"%s %u","direct",42) ||
        debug_print(0,2,"%u",42) ||
        DbgPrint("%02000d",1) ||
        DbgPrint(NULL)!=(long)0xc000000d)
        ExitProcess(12);
    ExitProcess(42);
}
