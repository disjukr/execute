typedef __WCHAR_TYPE__ WCHAR;
typedef unsigned short USHORT;
typedef unsigned ULONG;
typedef union { unsigned char bytes[4]; ULONG word; } Address4;
typedef union { unsigned char bytes[16]; unsigned long long alignment[2]; USHORT words[8]; } Address6;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(char *) RtlIpv4AddressToStringA(const Address4 *, char *);
IMPORT(WCHAR *) RtlIpv4AddressToStringW(const Address4 *, WCHAR *);
IMPORT(ULONG) RtlIpv4AddressToStringExA(const Address4 *, USHORT, char *, ULONG *);
IMPORT(ULONG) RtlIpv4AddressToStringExW(const Address4 *, USHORT, WCHAR *, ULONG *);
IMPORT(char *) RtlIpv6AddressToStringA(const Address6 *, char *);
IMPORT(WCHAR *) RtlIpv6AddressToStringW(const Address6 *, WCHAR *);
IMPORT(ULONG) RtlIpv6AddressToStringExA(const Address6 *, ULONG, USHORT, char *, ULONG *);
IMPORT(ULONG) RtlIpv6AddressToStringExW(const Address6 *, ULONG, USHORT, WCHAR *, ULONG *);
IMPORT(ULONG) RtlIpv6StringToAddressExA(const char *, Address6 *, ULONG *, USHORT *);
IMPORT(void) ExitProcess(ULONG);

#define INVALID_PARAMETER 0xc000000du
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static int eq(const char *p, const char *q)
{
    for (; *q; ++p, ++q) if (*p != *q) return 0;
    return !*p;
}
static int eqw(const WCHAR *p, const WCHAR *q)
{
    for (; *q; ++p, ++q) if (*p != *q) return 0;
    return !*p;
}

void start(void)
{
    static const Address4 testnet = {.bytes = {203, 0, 113, 9}};
    static const char v4text[] = "203.0.113.9";
    static const WCHAR wv4text[] = L"203.0.113.9";
    char buf[64];
    WCHAR wide[64];
    ULONG n;
    if (RtlIpv4AddressToStringA(&testnet, buf) != buf + sizeof(v4text) - 1 ||
        !eq(buf, v4text)) ExitProcess(1);
    if (RtlIpv4AddressToStringW(&testnet, wide) != wide + COUNT(wv4text) - 1 ||
        !eqw(wide, wv4text)) ExitProcess(2);

    static const char a4port[] = "203.0.113.9:443";
    static const WCHAR w4port[] = L"203.0.113.9:65535";
    n = 1;
    buf[0] = '#';
    if (RtlIpv4AddressToStringExA(&testnet, 0xbb01, buf, &n) != INVALID_PARAMETER ||
        n != sizeof(a4port) || buf[0] != '#') ExitProcess(3);
    if (RtlIpv4AddressToStringExA(&testnet, 0xbb01, buf, &n) ||
        n != sizeof(a4port) || !eq(buf, a4port)) ExitProcess(4);
    n = COUNT(wide);
    if (RtlIpv4AddressToStringExW(&testnet, 65535, wide, &n) ||
        n != COUNT(w4port) || !eqw(wide, w4port)) ExitProcess(5);

    static const Address6 doc6 = {.bytes = {0x20, 1, 0x0d, 0xb8, [15] = 0x0a}};
    static const char ip6[] = "2001:db8::a";
    static const WCHAR wip6[] = L"2001:db8::a";
    buf[45] = '#';
    wide[45] = '#';
    if (RtlIpv6AddressToStringA(&doc6, buf) != buf + sizeof(ip6) - 1 ||
        !eq(buf, ip6) || buf[45]) ExitProcess(6);
    if (RtlIpv6AddressToStringW(&doc6, wide) != wide + COUNT(wip6) - 1 ||
        !eqw(wide, wip6) || wide[45]) ExitProcess(7);

    static const Address6 local = {.bytes = {0xfe, 0x80, [15] = 1}};
    static const char endpoint[] = "[fe80::1%4294967295]:443";
    n = COUNT(buf);
    if (RtlIpv6AddressToStringExA(&local, 0xffffffff, 0xbb01, buf, &n) ||
        n != sizeof(endpoint) || !eq(buf, endpoint)) ExitProcess(8);
    Address6 parsed;
    ULONG scope;
    USHORT port;
    if (RtlIpv6StringToAddressExA(buf, &parsed, &scope, &port) ||
        scope != 0xffffffff || port != 0xbb01) ExitProcess(9);
    for (int i = 0; i < 16; i++) if (parsed.bytes[i] != local.bytes[i]) ExitProcess(10);

    static const Address6 mapped = {.bytes = {[10] = 0xff, 0xff, 203, 0, 113, 9}};
    static const WCHAR mappedtext[] = L"::ffff:203.0.113.9";
    n = 0;
    wide[0] = '#';
    if (RtlIpv6AddressToStringExW(&mapped, 0, 0, wide, &n) != INVALID_PARAMETER ||
        n != COUNT(mappedtext) || wide[0] != '#') ExitProcess(11);
    if (RtlIpv6AddressToStringExW(&mapped, 0, 0, wide, &n) ||
        n != COUNT(mappedtext) || !eqw(wide, mappedtext)) ExitProcess(12);

    static const Address6 none = {0};
    if (RtlIpv6AddressToStringA(&none, buf) != buf + 2 || !eq(buf, "::")) ExitProcess(13);
    ExitProcess(42);
}
