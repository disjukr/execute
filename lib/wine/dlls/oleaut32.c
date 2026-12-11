#include "oleaut32-port.h"
#include "variant.h"

/* The pinned Wine sources use these IIDs to tag interface SAFEARRAYs. */
const IID IID_IUnknown = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
const IID IID_IDispatch = {0x00020400, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};

WINE_DEFAULT_DEBUG_CHANNEL(ole);
WINE_DECLARE_DEBUG_CHANNEL(heap);

#include "wine-oleaut-memory.inc"
#include "wine-bstr.inc"
#include "wine-variant-lifetime.inc"

static BOOL automation_iswspace(WCHAR ch)
{
    WORD type;
    return GetStringTypeW(CT_CTYPE1, &ch, 1, &type) && (type & C1_SPACE);
}

#undef iswspace
#define iswspace automation_iswspace
#include "wine-variant-coercion.inc"

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH)
        bstr_cache_enabled = !GetEnvironmentVariableW(L"oanocache", NULL, 0);
    return TRUE;
}
