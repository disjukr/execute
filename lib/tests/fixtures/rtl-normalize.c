typedef unsigned short WCHAR;
typedef unsigned char BOOLEAN;
#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(unsigned) RtlNormalizeString(unsigned, const WCHAR *, int, WCHAR *, int *);
IMPORT(unsigned) RtlIsNormalizedString(unsigned, const WCHAR *, int, BOOLEAN *);
IMPORT(void) ExitProcess(unsigned);

#define NFC 1
#define NFD 2
#define NFKC 5
#define NFKD 6
#define IDNA 13
#define BUFFER_TOO_SMALL 0xc0000023u
#define INVALID_PARAMETER 0xc000000du
#define OBJECT_NAME_NOT_FOUND 0xc0000034u
#define NO_UNICODE_TRANSLATION 0xc0000717u

static int matches(const WCHAR *actual, const WCHAR *expected, int length)
{
    for (int i = 0; i < length; i++) if (actual[i] != expected[i]) return 0;
    return 1;
}

static int convert(unsigned form, const WCHAR *src, int source_len, const WCHAR *want, int size)
{
    WCHAR dst[128];
    int capacity = 0;
    if (RtlNormalizeString(form, src, source_len, 0, &capacity) ||
        capacity < size || capacity >= sizeof(dst)/sizeof(dst[0])) return 0;
    for (int i = 0; i < sizeof(dst)/sizeof(dst[0]); i++) dst[i] = 0xdead;
    return !RtlNormalizeString(form, src, source_len, dst, &capacity) &&
           capacity == size && matches(dst, want, size) && dst[capacity] == 0xdead;
}

void start(void)
{
    static const WCHAR composed[] = {0x1e0c, 0x0307, 0};
    static const WCHAR reordered[] = {'D', 0x0307, 0x0323, 0};
    static const WCHAR canonical[] = {'D', 0x0323, 0x0307, 0};
    if (!convert(NFC, reordered, -1, composed, 3) ||
        !convert(NFD, composed, 2, canonical, 3)) ExitProcess(1);

    static const WCHAR compatibility[] = {0xfb03, 0xc9, 0};
    static const WCHAR comp_result[] = {'f', 'f', 'i', 0xc9, 0};
    static const WCHAR decomp_result[] = {'f', 'f', 'i', 'E', 0x301, 0};
    if (!convert(NFKC, compatibility, -1, comp_result, 5) ||
        !convert(NFKD, compatibility, -1, decomp_result, 6)) ExitProcess(2);

    static const WCHAR hangul[] = {0xac01, 0xd83d, 0xde00, 0};
    static const WCHAR jamo[] = {0x1100, 0x1161, 0x11a8, 0xd83d, 0xde00, 0};
    if (!convert(NFD, hangul, -1, jamo, 6) ||
        !convert(NFC, jamo, -1, hangul, 4)) ExitProcess(3);

    BOOLEAN yes = 13;
    if (RtlIsNormalizedString(NFC, reordered, -1, &yes) || yes != 0 ||
        RtlIsNormalizedString(NFC, composed, 2, &yes) || yes != 1 ||
        RtlIsNormalizedString(NFD, reordered, -1, &yes) || yes != 0 ||
        RtlIsNormalizedString(NFD, canonical, 3, &yes) || yes != 1 ||
        RtlIsNormalizedString(NFC, jamo, 5, &yes) || yes != 0) ExitProcess(4);

    static const WCHAR domain[] = {'A', 'b', 'C', 0};
    static const WCHAR normalized_domain[] = {'a', 'b', 'c', 0};
    if (!convert(IDNA, domain, -1, normalized_domain, 4)) ExitProcess(5);

    WCHAR dst[4] = {0xdead, 0xdead, 0xdead, 0xdead};
    int n = 1;
    if (RtlNormalizeString(NFC, reordered, -1, dst, &n) != BUFFER_TOO_SMALL ||
        n != 3 || dst[0] != 0xdead) ExitProcess(6);

    n = 4;
    static const WCHAR invalid[] = {0xd800, 'x', 0};
    if (RtlNormalizeString(NFD, invalid, 2, dst, &n) != NO_UNICODE_TRANSLATION ||
        RtlIsNormalizedString(NFC, invalid, 2, &yes) != NO_UNICODE_TRANSLATION)
        ExitProcess(7);

    n = 0;
    if (RtlNormalizeString(0, domain, -1, 0, &n) != INVALID_PARAMETER ||
        RtlNormalizeString(3, domain, -1, 0, &n) != OBJECT_NAME_NOT_FOUND ||
        RtlIsNormalizedString(16, domain, -1, &yes) != OBJECT_NAME_NOT_FOUND)
        ExitProcess(8);
    ExitProcess(42);
}
