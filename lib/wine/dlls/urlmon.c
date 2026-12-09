#include <windows.h>
#include <urlmon.h>
#include <string.h>
#include <wchar.h>

#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#include "wine-urlmon-string.inc"

/* Wine's HKCR Content Type lookup, routed to the optional guest registry. */
static HRESULT find_mime_from_ext(const WCHAR *extension, WCHAR **result)
{
    HMODULE registry = GetModuleHandleW(L"advapi32.dll");
    if (!registry) registry = LoadLibraryW(L"advapi32.dll");
    if (!registry) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    LSTATUS (WINAPI *open_key)(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY) =
        (void *)GetProcAddress(registry, "RegOpenKeyExW");
    LSTATUS (WINAPI *read_value)(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD) =
        (void *)GetProcAddress(registry, "RegQueryValueExW");
    LSTATUS (WINAPI *close_key)(HKEY) = (void *)GetProcAddress(registry, "RegCloseKey");
    if (!open_key || !read_value || !close_key) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);

    HKEY key;
    LSTATUS status = open_key(HKEY_CLASSES_ROOT, extension, 0, KEY_QUERY_VALUE, &key);
    if (status != ERROR_SUCCESS) return HRESULT_FROM_WIN32(status);
    WCHAR mime[64];
    DWORD size = sizeof(mime), type;
    status = read_value(key, L"Content Type", NULL, &type, (BYTE *)mime, &size);
    close_key(key);
    if (status != ERROR_SUCCESS) return HRESULT_FROM_WIN32(status);
    if (type != REG_SZ || size < sizeof(WCHAR) || size % sizeof(WCHAR) ||
        size > sizeof(mime) || mime[size / sizeof(WCHAR) - 1])
        return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    WCHAR *copy = CoTaskMemAlloc(size);
    if (!copy) return E_OUTOFMEMORY;
    memcpy(copy, mime, size);
    *result = copy;
    return S_OK;
}

static void *mime_alloc(SIZE_T size) { return HeapAlloc(GetProcessHeap(), 0, size); }
static void mime_free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
#define malloc mime_alloc
#define free mime_free
#include "wine-urlmon-mime.inc"
