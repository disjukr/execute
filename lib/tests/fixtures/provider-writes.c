#include <windows.h>

void start(void)
{
    BYTE value[] = {0x00, 0xff, 0x1c, 0x00};
    DWORD size = sizeof(value), written = 0, type = 0;
    BYTE actual[sizeof(value)] = {0};
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\ExecuteHostWriteSmoke_bf83c8b2",
                      0, KEY_READ | KEY_WRITE | KEY_WOW64_64KEY, &key)) ExitProcess(2);
    if (RegSetValueExW(key, L"ExecuteProof", 0, REG_BINARY, value, size)) ExitProcess(3);
    if (RegQueryValueExW(key, L"ExecuteProof", 0, &type, actual, &size) ||
        type != REG_BINARY || size != sizeof(value)) ExitProcess(4);
    for (unsigned i = 0; i < sizeof(value); i++) if (actual[i] != value[i]) ExitProcess(5);
    /* The legacy API writes the default REG_SZ, including the terminator,
       even when the caller supplies a zero or inaccurate byte count. */
    if (RegSetValueW(key, NULL, REG_BINARY, L"x", 0) != ERROR_INVALID_PARAMETER ||
        RegSetValueW(key, NULL, REG_SZ, NULL, 0) != ERROR_INVALID_PARAMETER)
        ExitProcess(15);
    if (RegSetValueW(key, L"Nested", REG_SZ, L"\xAC00z", 0)) ExitProcess(16);
    if (RegSetValueW(key, NULL, REG_SZ, L"", 77) != ERROR_ACCESS_DENIED) ExitProcess(17);
    if (RegSetValueA(key, "Nested", REG_SZ, "abc", 1)) ExitProcess(18);
    if (RegCloseKey(key)) ExitProcess(6);
    DWORD disposition=0;
    if (RegCreateKeyExW(HKEY_CURRENT_USER,L"Software\\ExecuteHostWriteSmoke_bf83c8b2",0,NULL,0,
            KEY_READ,NULL,&key,&disposition) || disposition!=REG_OPENED_EXISTING_KEY || RegCloseKey(key))
        ExitProcess(13);
    if (RegCreateKeyW(HKEY_CURRENT_USER,L"Software\\ExecuteHostWriteSmoke_bf83c8b2",&key) || RegCloseKey(key))
        ExitProcess(14);
    if (RegCreateKeyA(HKEY_CURRENT_USER,"Software\\ExecuteHostWriteSmoke_bf83c8b2",&key) || RegCloseKey(key))
        ExitProcess(19);
    HANDLE file = CreateFileW(L"execute-write-proof.bin", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) ExitProcess(7);
    if (!WriteFile(file, value, sizeof(value), &written, NULL) || written != sizeof(value)) ExitProcess(8);
    HMODULE kb = LoadLibraryW(L"kernelbase.dll");
    BOOL (WINAPI *set_eof)(HANDLE) = kb ? (void *)GetProcAddress(kb, "SetEndOfFile") : NULL;
    DWORD (WINAPI *attributes)(LPCWSTR) = kb ? (void *)GetProcAddress(kb, "GetFileAttributesW") : NULL;
    BOOL (WINAPI *exists)(LPCWSTR) = kb ? (void *)GetProcAddress(kb, "PathFileExistsW") : NULL;
    if (!attributes || !exists || attributes(L"execute-write-proof.bin") != FILE_ATTRIBUTE_NORMAL ||
        !exists(L"execute-write-proof.bin") || exists(L"missing.bin") || GetLastError() != ERROR_FILE_NOT_FOUND)
        ExitProcess(12);
    if (!set_eof || !set_eof(file)) ExitProcess(10);
    if (set_eof(INVALID_HANDLE_VALUE) || GetLastError() != ERROR_INVALID_HANDLE) ExitProcess(11);
    if (!CloseHandle(file)) ExitProcess(9);
    ExitProcess(42);
}
