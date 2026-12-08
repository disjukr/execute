typedef unsigned char BYTE;
typedef unsigned ULONG;
typedef struct { BYTE bytes[6]; } Authority;
typedef struct { BYTE revision, count; Authority id; ULONG sub[15]; } Sid;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(ULONG) RtlAllocateAndInitializeSid(const Authority *, BYTE, ULONG, ULONG, ULONG, ULONG,
                                        ULONG, ULONG, ULONG, ULONG, Sid **);
IMPORT(ULONG) RtlFreeSid(Sid *);
IMPORT(ULONG) RtlLengthRequiredSid(ULONG);
IMPORT(ULONG) RtlLengthSid(const Sid *);
IMPORT(ULONG) RtlInitializeSid(Sid *, const Authority *, BYTE);
IMPORT(ULONG *) RtlSubAuthoritySid(Sid *, ULONG);
IMPORT(Authority *) RtlIdentifierAuthoritySid(Sid *);
IMPORT(BYTE *) RtlSubAuthorityCountSid(Sid *);
IMPORT(ULONG) RtlCopySid(ULONG, Sid *, const Sid *);
IMPORT(BYTE) RtlValidSid(const Sid *);
IMPORT(int) RtlEqualSid(const Sid *, const Sid *);
IMPORT(int) RtlEqualPrefixSid(const Sid *, const Sid *);
IMPORT(void) ExitProcess(ULONG);

#define INVALID_PARAMETER 0xc000000du
#define INVALID_SID 0xc0000078u
#define BUFFER_TOO_SMALL 0xc0000023u

void start(void)
{
    const Authority nt = {{0,0,0,0,0,5}};
    const Authority other = {{0,0,0,0,0,9}};
    Sid a = {0}, b = {0}, alternate = {0};
    if (RtlLengthRequiredSid(0) != 8 || RtlLengthRequiredSid(3) != 20 ||
        RtlLengthRequiredSid(15) != sizeof(Sid)) ExitProcess(1);
    a.sub[3] = 0xdeadbeef;
    if (RtlInitializeSid(&a, &nt, 3) || a.revision != 1 || a.count != 3 ||
        RtlLengthSid(&a) != 20 || a.sub[0] || a.sub[1] || a.sub[2] ||
        a.sub[3] != 0xdeadbeef || !RtlValidSid(&a)) ExitProcess(2);
    if (RtlSubAuthoritySid(&a, 2) != &a.sub[2] ||
        RtlIdentifierAuthoritySid(&a) != &a.id || a.id.bytes[5] != 5 ||
        RtlSubAuthorityCountSid(&a) != &a.count) ExitProcess(3);

    *RtlSubAuthoritySid(&a, 0) = 21;
    a.sub[1] = 0x80000000u; a.sub[2] = 42;
    if (RtlCopySid(19, &b, &a) != BUFFER_TOO_SMALL || b.revision ||
        RtlCopySid(20, &b, &a) || !RtlEqualSid(&a, &b) || !RtlEqualPrefixSid(&a, &b))
        ExitProcess(4);
    b.sub[2] = 43;
    if (RtlEqualSid(&a, &b) || !RtlEqualPrefixSid(&a, &b)) ExitProcess(5);
    b.sub[1] ^= 1;
    if (RtlEqualPrefixSid(&a, &b)) ExitProcess(6);

    if (RtlInitializeSid(&alternate, &other, 3) ||
        RtlEqualPrefixSid(&a, &alternate) || RtlEqualSid(&a, &alternate) ||
        RtlInitializeSid(&alternate, &nt, 16) != INVALID_PARAMETER ||
        alternate.id.bytes[5] != 9) ExitProcess(7);
    alternate.revision = 3;
    if (RtlValidSid(&alternate) || RtlValidSid(0) ||
        RtlValidSid((const Sid *)~0ULL) || RtlEqualSid(&a, (const Sid *)~0ULL))
        ExitProcess(8);
    alternate.revision = 1;
    alternate.count = 16;
    if (RtlValidSid(&alternate)) ExitProcess(9);

    Sid *heap = 0;
    if (RtlAllocateAndInitializeSid(&nt, 9, 1, 2, 3, 4, 5, 6, 7, 8, &heap) != INVALID_SID ||
        heap || RtlAllocateAndInitializeSid(&nt, 8, 1, 2, 3, 4, 5, 6, 7, 0xabcdef01u, &heap) ||
        !heap || !RtlValidSid(heap) || RtlLengthSid(heap) != 40 || heap->count != 8 ||
        heap->id.bytes[5] != 5 || heap->sub[7] != 0xabcdef01u) ExitProcess(10);
    for (ULONG i = 0; i < 7; ++i) if (heap->sub[i] != i + 1) ExitProcess(11);
    if (RtlFreeSid(heap)) ExitProcess(12);
    ExitProcess(42);
}
