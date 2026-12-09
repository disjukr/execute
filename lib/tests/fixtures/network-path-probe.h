static void check_network_path(void)
{
    HMODULE paths = LoadLibraryW(L"shlwapi.dll");
    if (!paths) ExitProcess(120);
    BOOL (WINAPI *network)(LPCWSTR) = (void *)required(paths, "PathIsNetworkPathW");
    if (!network(L"\\\\server\\share") || !network(L"D:\\path") ||
        network(L"C:\\path") || network(L"relative") || network(NULL))
        ExitProcess(121);
}
