#include <urlmon.h>

static BOOL mime_equal(const WCHAR *actual, const WCHAR *expected)
{
    if (!actual) return FALSE;
    while (*actual && *actual == *expected) { actual++; expected++; }
    return *actual == *expected;
}

static void check_urlmon_mime(void)
{
    HMODULE urlmon = LoadLibraryW(L"urlmon.dll");
    HMODULE combase = GetModuleHandleW(L"combase.dll");
    if (!urlmon || !combase) ExitProcess(115);
    HRESULT (WINAPI *find)(LPBC, LPCWSTR, void *, DWORD, LPCWSTR, DWORD, LPWSTR *, DWORD) =
        (void *)required(urlmon, "FindMimeFromData");
    void (WINAPI *release)(void *) = (void *)required(combase, "CoTaskMemFree");
    static BYTE png[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0};
    WCHAR *mime;
    if (find(NULL, NULL, png, sizeof(png), NULL, 0, &mime, 0) != S_OK ||
        !mime_equal(mime, L"image/x-png"))
        ExitProcess(116);
    release(mime);
    if (find(NULL, L"file:///sample", NULL, 0, L"text/plain; charset=utf-8", 0, &mime, 0) != S_OK ||
        !mime_equal(mime, L"text/plain"))
        ExitProcess(117);
    release(mime);
    if (find(NULL, L"file:///sample.execmime?query=1", NULL, 0, NULL, 0, &mime, 0) != S_OK ||
        !mime_equal(mime, L"application/x-execute-probe"))
        ExitProcess(118);
    release(mime);
    if (find(NULL, NULL, NULL, 0, NULL, 0, &mime, 0) != E_INVALIDARG ||
        find(NULL, L"file:///sample.unknown", NULL, 0, NULL, 0, &mime, 0) != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
        ExitProcess(119);
}
