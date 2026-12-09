#include <winver.h>

static void check_version_query(void)
{
    HMODULE version = LoadLibraryW(L"version.dll");
    if (!version) ExitProcess(110);
    BOOL (WINAPI *query)(LPCVOID, LPCWSTR, LPVOID *, PUINT) = (void *)required(version, "VerQueryValueW");
    BOOL (WINAPI *query_a)(LPCVOID, LPCSTR, LPVOID *, PUINT) = (void *)required(version, "VerQueryValueA");
    enum { root_size = 92, item_size = 26, resource_size = root_size + item_size };
    static union {
        DWORD align;
        USHORT words[resource_size + 2];
    } resource = {.words = {
        resource_size, sizeof(VS_FIXEDFILEINFO), 0,
        'V','S','_','V','E','R','S','I','O','N','_','I','N','F','O',0,0,
        0x04bd, 0xfeef, 0, 1, 9, 1,
        [root_size/2] = item_size, 3, 1, 'S','a','m','p','l','e',0, 'O','K',0,
    }};

    void *value;
    UINT length;
    if (!query(resource.words, L"\\", &value, &length) ||
        length != sizeof(VS_FIXEDFILEINFO) ||
        ((VS_FIXEDFILEINFO *)value)->dwSignature != VS_FFI_SIGNATURE ||
        ((VS_FIXEDFILEINFO *)value)->dwFileVersionMS != 0x00010009)
        ExitProcess(111);
    if (!query(resource.words, L"\\sAmPlE", &value, &length) ||
        length != 3 || ((WCHAR *)value)[0] != L'O' || ((WCHAR *)value)[2])
        ExitProcess(112);
    if (!query_a(resource.words, "\\sample", &value, &length) ||
        length != 3 || ((char *)value)[1] != 'K' || ((char *)value)[2])
        ExitProcess(113);
    if (query(resource.words, L"\\missing", &value, &length) ||
        length || GetLastError() != ERROR_RESOURCE_TYPE_NOT_FOUND)
        ExitProcess(114);
}
