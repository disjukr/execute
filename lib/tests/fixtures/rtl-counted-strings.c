typedef unsigned short WCHAR;
typedef unsigned short USHORT;
typedef signed char CHAR;
typedef struct { USHORT length, maximum; void *buffer; } String;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(void) RtlInitString(String *, const char *);
IMPORT(void) RtlInitUnicodeString(String *, const WCHAR *);
IMPORT(void) RtlCopyString(String *, const String *);
IMPORT(void) RtlCopyUnicodeString(String *, const String *);
IMPORT(unsigned) RtlDuplicateUnicodeString(int, const String *, String *);
IMPORT(void) RtlEraseUnicodeString(String *);
IMPORT(void) RtlFreeUnicodeString(String *);
IMPORT(int) RtlCompareString(const String *, const String *, unsigned char);
IMPORT(int) RtlCompareUnicodeString(const String *, const String *, unsigned char);
IMPORT(int) RtlCompareUnicodeStrings(const WCHAR *, unsigned long long, const WCHAR *, unsigned long long, unsigned char);
IMPORT(unsigned char) RtlEqualString(const String *, const String *, unsigned char);
IMPORT(unsigned char) RtlEqualUnicodeString(const String *, const String *, unsigned char);
IMPORT(unsigned char) RtlPrefixString(const String *, const String *, unsigned char);
IMPORT(unsigned char) RtlPrefixUnicodeString(const String *, const String *, unsigned char);
IMPORT(unsigned) RtlHashUnicodeString(const String *, unsigned char, unsigned, unsigned *);
IMPORT(unsigned) RtlAppendAsciizToString(String *, const char *);
IMPORT(unsigned) RtlAppendStringToString(String *, const String *);
IMPORT(unsigned) RtlAppendUnicodeToString(String *, const WCHAR *);
IMPORT(unsigned) RtlAppendUnicodeStringToString(String *, const String *);
IMPORT(unsigned) RtlFindCharInUnicodeString(int, const String *, const String *, USHORT *);
IMPORT(CHAR) RtlUpperChar(CHAR);
IMPORT(void) RtlUpperString(String *, const String *);
IMPORT(void) ExitProcess(unsigned);

static const WCHAR ab[] = {'a','B',0}, AB[] = {'A','b',0}, abc[] = {'A','B','c',0},
                   needle[] = {'B',0}, miss[] = {'z',0}, tail[] = {'x',0},
                   nul_b[] = {'a',0,'b'}, nul_c[] = {'A',0,'c'};
#define BUFFER_TOO_SMALL 0xc0000023u
#define INVALID_PARAMETER 0xc000000du
#define NOT_FOUND 0xc0000225u

void start(void)
{
    String lo, hi, longer;
    RtlInitString(&lo, "aB");
    RtlInitString(&hi, "Ab");
    RtlInitString(&longer, "ABc");
    if (lo.length != 2 || lo.maximum != 3 || !RtlEqualString(&lo, &hi, 1) ||
        RtlEqualString(&lo, &hi, 0) || RtlCompareString(&lo, &hi, 1) ||
        RtlCompareString(&lo, &hi, 0) <= 0 || !RtlPrefixString(&lo, &longer, 1) ||
        RtlPrefixString(&longer, &lo, 1) || RtlPrefixString(&lo, &longer, 0))
        ExitProcess(1);

    char narrow[6] = {'!','!','!','!','!','!'};
    String ansi = {0,5,narrow};
    RtlCopyString(&ansi, &lo);
    if (ansi.length != 2 || narrow[0] != 'a' || narrow[1] != 'B'|| narrow[2] != '!') ExitProcess(2);
    if (RtlAppendAsciizToString(&ansi, "c") || RtlAppendStringToString(&ansi, &hi) ||
        ansi.length != 5 || narrow[2] != 'c' || narrow[3] != 'A' || narrow[4] != 'b' ||
        narrow[5] != '!') ExitProcess(3);
    if (RtlAppendAsciizToString(&ansi, "z") != BUFFER_TOO_SMALL ||
        RtlAppendStringToString(&ansi, &lo) != BUFFER_TOO_SMALL ||
        ansi.length != 5 || narrow[5] != '!') ExitProcess(4);
    RtlCopyString(&ansi, 0);
    if (ansi.length || narrow[0] != 'a') ExitProcess(5);
    ansi.maximum = 2;
    RtlUpperString(&ansi, &longer);
    if (RtlUpperChar('y') != 'Y' || (unsigned char)RtlUpperChar((CHAR)0xe1) != 0xe1 ||
        ansi.length != 2 || narrow[0] != 'A' || narrow[1] != 'B' || narrow[2] != 'c')
        ExitProcess(6);

    RtlInitUnicodeString(&lo, ab);
    RtlInitUnicodeString(&hi, AB);
    RtlInitUnicodeString(&longer, abc);
    if (!RtlEqualUnicodeString(&lo,&hi,1) || RtlEqualUnicodeString(&lo,&hi,0) ||
        RtlCompareUnicodeString(&lo,&hi,1) || RtlCompareUnicodeString(&lo,&hi,0) <= 0 ||
        !RtlPrefixUnicodeString(&lo,&longer,1) || RtlPrefixUnicodeString(&lo,&longer,0) ||
        RtlPrefixUnicodeString(&longer,&lo,1) ||
        RtlCompareUnicodeStrings(ab,2,AB,2,1) ||
        RtlCompareUnicodeStrings(ab,2,AB,2,0) <= 0 ||
        RtlCompareUnicodeStrings(nul_b,3,nul_c,3,1) >= 0)
        ExitProcess(7);

    unsigned hash = 0;
    if (RtlHashUnicodeString(&lo,1,0,&hash) || hash != 'A'*65599u+'B' ||
        RtlHashUnicodeString(&lo,0,1,&hash) || hash != 'a'*65599u+'B' ||
        RtlHashUnicodeString(&lo, 0, 2, &hash) != INVALID_PARAMETER)
        ExitProcess(8);

    WCHAR wide[6] = {'!','!','!','!','!','!'};
    String uni = {0,8,wide};
    RtlCopyUnicodeString(&uni,&lo);
    if (uni.length != 4 || wide[0] != 'a' || wide[1] != 'B' || wide[2] != 0 ||
        RtlAppendUnicodeToString(&uni,tail) || uni.length != 6 || wide[2] != 'x' ||
        wide[3] != 0 || wide[4] != '!') ExitProcess(9);
    if (RtlAppendUnicodeStringToString(&uni,&hi) != BUFFER_TOO_SMALL || uni.length != 6)
        ExitProcess(10);
    uni.maximum = 10;
    if (RtlAppendUnicodeStringToString(&uni,&hi) || uni.length != 10 || wide[3] != 'A' ||
        wide[4] != 'b' || wide[5] != '!') ExitProcess(11);
    uni.maximum = 4;
    RtlCopyUnicodeString(&uni,&longer);
    if (uni.length != 4 || wide[0] != 'A' || wide[1] != 'B' || wide[2] != 'x') ExitProcess(12);

    String allocated, search;
    if (RtlDuplicateUnicodeString(2,&lo,&allocated) != INVALID_PARAMETER ||
        RtlDuplicateUnicodeString(1,&lo,&allocated) || allocated.length != 4 ||
        allocated.maximum != 6 || allocated.buffer == lo.buffer ||
        ((WCHAR *)allocated.buffer)[2] != 0 || !RtlEqualUnicodeString(&lo,&allocated,0))
        ExitProcess(13);
    RtlEraseUnicodeString(&allocated);
    if (allocated.length || allocated.maximum != 6 || ((WCHAR *)allocated.buffer)[0] ||
        ((WCHAR *)allocated.buffer)[1] || ((WCHAR *)allocated.buffer)[2]) ExitProcess(14);
    RtlFreeUnicodeString(&allocated);

    USHORT pos = 0xffff;
    RtlInitUnicodeString(&search,needle);
    if (RtlFindCharInUnicodeString(0,&longer,&search,&pos) || pos != 4 ||
        RtlFindCharInUnicodeString(1,&longer,&search,&pos) || pos != 2 ||
        RtlFindCharInUnicodeString(2,&longer,&search,&pos) || pos != 2)
        ExitProcess(15);
    RtlInitUnicodeString(&search,miss);
    if (RtlFindCharInUnicodeString(0,&longer,&search,&pos) != NOT_FOUND || pos) ExitProcess(16);
    ExitProcess(42);
}
