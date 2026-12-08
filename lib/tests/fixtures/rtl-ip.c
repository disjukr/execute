typedef __WCHAR_TYPE__ WCHAR;
typedef unsigned char BOOLEAN;
typedef unsigned short USHORT;
typedef unsigned ULONG;
typedef union { unsigned char bytes[4]; ULONG word; } Address4;
typedef union { unsigned char bytes[16]; USHORT words[8]; } Address6;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(ULONG) RtlIpv4StringToAddressA(const char *, BOOLEAN, const char **, Address4 *);
IMPORT(ULONG) RtlIpv4StringToAddressW(const WCHAR *, BOOLEAN, const WCHAR **, Address4 *);
IMPORT(ULONG) RtlIpv4StringToAddressExA(const char *, BOOLEAN, Address4 *, USHORT *);
IMPORT(ULONG) RtlIpv4StringToAddressExW(const WCHAR *, BOOLEAN, Address4 *, USHORT *);
IMPORT(ULONG) RtlIpv6StringToAddressA(const char *, const char **, Address6 *);
IMPORT(ULONG) RtlIpv6StringToAddressW(const WCHAR *, const WCHAR **, Address6 *);
IMPORT(ULONG) RtlIpv6StringToAddressExA(const char *, Address6 *, ULONG *, USHORT *);
IMPORT(ULONG) RtlIpv6StringToAddressExW(const WCHAR *, Address6 *, ULONG *, USHORT *);
IMPORT(void) ExitProcess(ULONG);

#define INVALID_PARAMETER 0xc000000du

static int eq(const unsigned char *p, const unsigned char *q, unsigned len)
{
    for (unsigned i = 0; i < len; i++) if (p[i] != q[i]) return 0;
    return 1;
}

void start(void)
{
    Address4 v4;
    Address6 v6;
    const char *tail;
    const WCHAR *wtail;
    USHORT port = 0xffff;
    ULONG scope = 0xffffffff;
    static const char slash[] = "192.0.2.5/rest";
    static const unsigned char test_net[4] = {192, 0, 2, 5};
    static const unsigned char loop4[4] = {127, 0, 0, 1};
    if (RtlIpv4StringToAddressA(slash, 1, &tail, &v4) ||
        tail != slash + 9 || !eq(v4.bytes, test_net, 4)) ExitProcess(1);

    static const WCHAR legacy[] = L"0x7f.1";
    if (RtlIpv4StringToAddressW(legacy, 0, &wtail, &v4) ||
        wtail != legacy + 6 || !eq(v4.bytes, loop4, 4) ||
        RtlIpv4StringToAddressW(legacy, 1, &wtail, &v4) != INVALID_PARAMETER) ExitProcess(2);

    if (RtlIpv4StringToAddressExA("192.0.2.5:443", 1, &v4, &port) ||
        !eq(v4.bytes, test_net, 4) || port != 0xbb01 ||
        RtlIpv4StringToAddressExA(slash, 1, &v4, &port) != INVALID_PARAMETER) ExitProcess(3);
    if (RtlIpv4StringToAddressExW(L"127.0.0.1:80", 1, &v4, &port) ||
        !eq(v4.bytes, loop4, 4) || port != 0x5000 ||
        RtlIpv4StringToAddressExW(L"256.0.0.1", 1, &v4, &port) != INVALID_PARAMETER ||
        RtlIpv4StringToAddressExW(L"127.0.0.1:65536", 1, &v4, &port) != INVALID_PARAMETER)
        ExitProcess(4);

    static const char loopzone[] = "::1%12";
    static const unsigned char loop6[16] = {[15] = 1};
    if (RtlIpv6StringToAddressA(loopzone, &tail, &v6) ||
        tail != loopzone + 3 || !eq(v6.bytes, loop6, 16)) ExitProcess(5);
    static const WCHAR prefix[] = L"2001:db8::a";
    static const unsigned char doc6[16] = {0x20, 1, 0x0d, 0xb8, [15] = 0x0a};
    if (RtlIpv6StringToAddressW(prefix, &wtail, &v6) ||
        wtail != prefix + 11 || !eq(v6.bytes, doc6, 16)) ExitProcess(6);

    static const unsigned char mapped[16] = {[10] = 0xff, 0xff, 192, 0, 2, 5};
    if (RtlIpv6StringToAddressExA("::ffff:192.0.2.5", &v6, &scope, &port) ||
        !eq(v6.bytes, mapped, 16) || scope || port ||
        RtlIpv6StringToAddressExA("2001:::1", &v6, &scope, &port) != INVALID_PARAMETER)
        ExitProcess(7);

    static const unsigned char local[16] = {0xfe, 0x80, [15] = 1};
    if (RtlIpv6StringToAddressExW(L"[fe80::1%12]:443", &v6, &scope, &port) ||
        !eq(v6.bytes, local, 16) || scope != 12 || port != 0xbb01 ||
        RtlIpv6StringToAddressExW(L"[fe80::1]:65536", &v6, &scope, &port) != INVALID_PARAMETER ||
        RtlIpv6StringToAddressExW(L"  ::1", &v6, &scope, &port) != INVALID_PARAMETER ||
        RtlIpv6StringToAddressExW(L"1:2:3:4:5:6:7:100000000", &v6, &scope, &port) != INVALID_PARAMETER)
        ExitProcess(8);

    ExitProcess(42);
}
