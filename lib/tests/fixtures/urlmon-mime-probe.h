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
    HRESULT (WINAPI *create)(LPCWSTR, DWORD, DWORD_PTR, IUri **) =
        (void *)required(urlmon, "CreateUri");
    void (WINAPI *free_string)(BSTR) =
        (void *)required(GetModuleHandleW(L"oleaut32.dll"), "SysFreeString");
    IUri *uri = NULL;
    BSTR value = NULL;
    if (create(L"HTTPS://Example.COM:443/one/../doc?q=1#top", 0, 0, &uri) != S_OK ||
        !uri || IUri_GetAbsoluteUri(uri, &value) != S_OK ||
        !mime_equal(value, L"https://example.com/doc?q=1#top")) ExitProcess(120);
    free_string(value);
    if (IUri_Release(uri) || create(L"path", 0, 0, &uri) != E_INVALIDARG || uri)
        ExitProcess(121);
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
