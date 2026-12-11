#define COBJMACROS
#define CONST_VTABLE
#include <initguid.h>
#include <winsock2.h>
#include <windows.h>
#include <urlmon.h>
#include <wininet.h>
#include <shlwapi.h>
#include <winternl.h>
#include <ws2tcpip.h>
#include <wctype.h>

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define ERR(...) ((void)0)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

NTSYSAPI WCHAR NTAPI RtlDowncaseUnicodeChar(WCHAR);
NTSYSAPI NTSTATUS NTAPI RtlIpv6StringToAddressW(LPCWSTR, LPCWSTR *, IN6_ADDR *);
static BOOL uri_type(WCHAR ch, WORD mask)
{
    WORD type;
    return GetStringTypeW(CT_CTYPE1, &ch, 1, &type) && (type & mask);
}
static int uri_compare(const WCHAR *a, const WCHAR *b, int count)
{
    int i;
    for (i = 0; i < count && a[i] && b[i]; ++i)
    {
        int diff = RtlDowncaseUnicodeChar(a[i]) - RtlDowncaseUnicodeChar(b[i]);
        if (diff) return diff;
    }
    return i == count ? 0 : a[i] - b[i];
}
static int uri_decimal(WCHAR *dest, unsigned int value)
{
    WCHAR digits[10];
    int count = 0;
    do { digits[count++] = L'0' + value % 10; } while ((value /= 10));
    for (int i = 0; i < count; ++i) dest[i] = digits[count - i - 1];
    dest[count] = 0;
    return count;
}
typedef int (WINAPI *idn_proc)(DWORD, LPCWSTR, int, LPWSTR, int);
static idn_proc uri_idn(const char *name)
{
    return (idn_proc)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), name);
}
static int uri_decode(DWORD flags, LPCWSTR input, int len, LPWSTR output, int size)
{
    idn_proc decode = uri_idn("IdnToUnicode");
    return decode ? decode(flags, input, len, output, size) : 0;
}
static HRESULT uri_punycode_length(const WCHAR *host, UINT length, UINT *result)
{
    idn_proc convert = uri_idn("IdnToAscii");
    int count;
    DWORD error;
    if (!convert) return E_NOTIMPL;
    count = convert(0, host, length, NULL, 0);
    if (!count)
    {
        error = GetLastError();
        return HRESULT_FROM_WIN32(error ? error : ERROR_INVALID_NAME);
    }
    *result = count;
    return S_OK;
}
#define IdnToUnicode uri_decode
#define IdnToAscii uri_idn("IdnToAscii")
#define swprintf(dest, size, format, value) uri_decimal(dest, value)
#define StrCmpNIW uri_compare
#define StrCmpNW wcsncmp
#define wcsnicmp uri_compare
#define lstrlenW wcslen
#undef iswcntrl
#undef iswupper
#undef iswspace
#define iswcntrl(ch) uri_type(ch, C1_CNTRL)
#define iswupper(ch) uri_type(ch, C1_UPPER)
#define towlower RtlDowncaseUnicodeChar
static const WCHAR *wmemchr(const WCHAR *text, WCHAR value, SIZE_T count)
{
    for (; count; --count, ++text)
        if (*text == value) return text;
    return NULL;
}

#include "wine-urlmon-uri.inc"
