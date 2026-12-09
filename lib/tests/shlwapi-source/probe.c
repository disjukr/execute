/* SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlwapi.h>

typedef HRESULT (WINAPI *escape_fn)(const WCHAR *, WCHAR *, DWORD *, DWORD);
typedef HRESULT (WINAPI *unescape_fn)(WCHAR *, WCHAR *, DWORD *, DWORD);
typedef HRESULT (WINAPI *path_fn)(const WCHAR *, WCHAR **, DWORD);

#define REQUIRE(condition, code) do { if (!(condition)) ExitProcess(code); } while (0)

static BOOL same(const WCHAR *a, const WCHAR *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

void mainCRTStartup(void)
{
    HMODULE module = LoadLibraryW(L".\\execute-shlwapi-check.dll");
    REQUIRE(module, 1);
    escape_fn escape = (escape_fn)GetProcAddress(module, "UrlEscapeW");
    unescape_fn unescape = (unescape_fn)GetProcAddress(module, "UrlUnescapeW");
    path_fn path_from_url = (path_fn)GetProcAddress(module, "PathCreateFromUrlAlloc");
    REQUIRE(escape && unescape && path_from_url, 2);

    WCHAR output[128], utf8_url[] = L"/%E2%82%AC";
    DWORD length = 3;
    REQUIRE(escape(L"a b", output, &length, 0) == E_POINTER && length == 6, 3);
    REQUIRE(escape(L"a b", output, &length, 0) == S_OK && length == 5 &&
            same(output, L"a%20b"), 4);
    length = 128;
    REQUIRE(unescape(utf8_url, output, &length, URL_UNESCAPE_AS_UTF8) == S_OK &&
            length == 2 && same(output, L"/\x20ac"), 5);
    WCHAR *path = NULL;
    REQUIRE(path_from_url(L"file:///C:/A%20B.txt", &path, 0) == S_OK && path &&
            same(path, L"C:\\A B.txt"), 6);
    REQUIRE(!LocalFree(path), 7);

    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    FARPROC full_path = GetProcAddress(kernel32, "GetFullPathNameW");
    REQUIRE(full_path && GetProcAddress(module, MAKEINTRESOURCEA(76)) == full_path, 8);
    ExitProcess(42);
}
