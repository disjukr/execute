typedef __WCHAR_TYPE__ WCHAR;
typedef struct { unsigned short length, maximum; const WCHAR *buffer; } String;
typedef struct {
    unsigned dword;
    unsigned short firstWord, secondWord;
    unsigned char tail[8];
} Guid;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(unsigned) RtlGUIDFromString(const String *, Guid *);
IMPORT(unsigned) RtlStringFromGUID(const Guid *, String *);
IMPORT(void) RtlFreeUnicodeString(String *);
IMPORT(void) ExitProcess(unsigned);

#define CHARS 38
#define INVALID_PARAMETER 0xc000000du

static int equal_guids(const Guid *a, const Guid *b)
{
    const unsigned char *left = (const unsigned char *)a, *right = (const unsigned char *)b;
    for (int i = 0; i < sizeof(*a); i++) if (left[i] != right[i]) return 0;
    return 1;
}

static int round_trip(String *out, const Guid *guid, const WCHAR *canonical)
{
    Guid parsed;
    if (RtlStringFromGUID(guid, out) || out->length != CHARS * sizeof(WCHAR) ||
        out->maximum != (CHARS + 1) * sizeof(WCHAR) || !out->buffer) return 0;
    for (int i = 0; i <= CHARS; i++) if (out->buffer[i] != canonical[i]) return 0;
    if (RtlGUIDFromString(out, &parsed) || !equal_guids(guid, &parsed)) return 0;
    RtlFreeUnicodeString(out);
    return !out->length && !out->maximum && !out->buffer;
}

void start(void)
{
    /* The input contains exactly 38 WCHARs; the NUL is not required. */
    static const WCHAR counted[CHARS] = L"{fe0203a4-0506-0708-f90a-0b0c0d0e0f0a}";
    static const WCHAR canonical[] = L"{FE0203A4-0506-0708-F90A-0B0C0D0E0F0A}";
    static const Guid expected = {0xfe0203a4, 0x0506, 0x0708,
                                   {0xf9, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x0a}};
    String input = {sizeof(counted), sizeof(counted), counted};
    Guid parsed;
    if (RtlGUIDFromString(&input, &parsed) || !equal_guids(&expected, &parsed)) ExitProcess(1);
    String heap_text = {0};
    if (!round_trip(&heap_text, &expected, canonical)) ExitProcess(2);

    static const Guid zero = {0};
    static const WCHAR zero_text[] = L"{00000000-0000-0000-0000-000000000000}";
    if (!round_trip(&heap_text, &zero, zero_text)) ExitProcess(3);

    static const WCHAR bad_close[CHARS] = L"{fe0203a4-0506-0708-f90a-0b0c0d0e0f0a]";
    static const WCHAR bad_separator[CHARS] = L"{fe0203a4-0506_0708-f90a-0b0c0d0e0f0a}";
    static const WCHAR bad_digit[CHARS] = L"{ge0203a4-0506-0708-f90a-0b0c0d0e0f0a}";
    input.buffer = bad_close;
    if (RtlGUIDFromString(&input, &parsed) != INVALID_PARAMETER) ExitProcess(4);
    input.buffer = bad_separator;
    if (RtlGUIDFromString(&input, &parsed) != INVALID_PARAMETER) ExitProcess(5);
    input.buffer = bad_digit;
    if (RtlGUIDFromString(&input, &parsed) != INVALID_PARAMETER) ExitProcess(6);
    ExitProcess(42);
}
