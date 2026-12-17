#include "oleaut32-port.h"
#include "variant.h"
#include <stdarg.h>

/* The pinned Wine sources use these IIDs to tag interface SAFEARRAYs. */
const IID IID_IUnknown = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
const IID IID_IDispatch = {0x00020400, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};

const IID GUID_NULL;
HMODULE hProxyDll;
WINE_DEFAULT_DEBUG_CHANNEL(ole);
WINE_DECLARE_DEBUG_CHANNEL(heap);

#include "wine-oleaut-memory.inc"
#include "wine-bstr.inc"
#ifdef _WIN64
#include "oleaut32-bstr-rpc.h"
#endif
#include "wine-variant-lifetime.inc"

#ifdef _WIN64
BOOL automation_ctype(WCHAR ch, WORD mask)
{
    WORD type;
    return GetStringTypeW(CT_CTYPE1, &ch, 1, &type) && (type & mask);
}

LCID automation_convert_locale(LCID lcid)
{
    WCHAR language[9];
    if (GetLocaleInfoW(lcid, LOCALE_ILANGUAGE, language, ARRAY_SIZE(language)))
        return wcstoul(language, NULL, 16);
    return lcid;
}

WCHAR DECLSPEC_IMPORT WINAPI RtlDowncaseUnicodeChar(WCHAR);

int automation_wcsnicmp(const WCHAR *left, const WCHAR *right, SIZE_T count)
{
    while (count--)
    {
        WCHAR a = RtlDowncaseUnicodeChar(*left++);
        WCHAR b = RtlDowncaseUnicodeChar(*right++);
        if (!a || a != b) return a - b;
    }
    return 0;
}

int automation_swprintf(WCHAR *buffer, SIZE_T count, const WCHAR *format, ...)
{
    va_list args;
    int result;
    va_start(args, format);
    result = __stdio_common_vswprintf(0, buffer, count, format, NULL, args);
    va_end(args);
    return result;
}

static void automation_copy_number(WCHAR *out, const WCHAR *text, int length)
{
    SIZE_T size = wcslen(text);
    if (size >= length) size = length - 1;
    memcpy(out, text, size * sizeof(WCHAR));
    out[size] = 0;
}

#include "wine-oleaut-number-format.inc"

/* These are private bindings for the small canonical strings emitted by
 * Wine's VARIANT formatter. The NLS patterns come from the guest locale. */
int WINAPI automation_number_format(LCID lcid, DWORD flags, const WCHAR *value,
                                    const NUMBERFMTW *format, WCHAR *buffer, int length)
{
    WCHAR language[9];
    if (!GetLocaleInfoW(lcid, LOCALE_ILANGUAGE, language, ARRAY_SIZE(language))) return 0;
    return get_number_format(lcid, flags, value, format, buffer, length);
}

int WINAPI automation_currency_format(LCID lcid, DWORD flags, const WCHAR *value,
                                      const CURRENCYFMTW *format, WCHAR *buffer, int length)
{
    WCHAR language[9];
    if (!GetLocaleInfoW(lcid, LOCALE_ILANGUAGE, language, ARRAY_SIZE(language))) return 0;
    return get_currency_format(lcid, flags, value, format, buffer, length);
}

#include "wine-variant-coercion.inc"
#endif

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        hProxyDll = instance;
        bstr_cache_enabled = !GetEnvironmentVariableW(L"oanocache", NULL, 0);
    }
    return TRUE;
}
