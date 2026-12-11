static void check_classic_theme_animation(HMODULE theme)
{
    HRESULT (WINAPI *timing)(HANDLE, int, void *, DWORD, DWORD *) =
        (void *)GetProcAddress(theme, "GetThemeTimingFunction");
    HRESULT (WINAPI *transform)(HANDLE, int, int, DWORD, void *, DWORD, DWORD *) =
        (void *)GetProcAddress(theme, "GetThemeAnimationTransform");
    HRESULT (WINAPI *property)(HANDLE, int, int, int, void *, DWORD, DWORD *) =
        (void *)GetProcAddress(theme, "GetThemeAnimationProperty");
    HANDLE invalid = (HANDLE)(UINT_PTR)42;
    DWORD value = 0x12345678, written = 0x87654321;

    if (!timing || !transform || !property ||
        timing(NULL, 1, &value, sizeof(value), &written) != E_INVALIDARG ||
        transform(NULL, 1, 1, 0, &value, sizeof(value), &written) != E_INVALIDARG ||
        property(NULL, 1, 1, 0, &value, sizeof(value), &written) != E_INVALIDARG)
        ExitProcess(443);
    if (timing(invalid, 1, &value, sizeof(value), &written) != E_HANDLE ||
        transform(invalid, 1, 1, 0, &value, sizeof(value), &written) != E_HANDLE ||
        property(invalid, 1, 1, 0, &value, sizeof(value), &written) != E_HANDLE ||
        timing(invalid, 1, NULL, 0, NULL) != E_HANDLE ||
        transform(invalid, 1, 1, 0, NULL, 0, NULL) != E_HANDLE ||
        property(invalid, 1, 1, 0, NULL, 0, NULL) != E_HANDLE ||
        value != 0x12345678 || written != 0x87654321)
        ExitProcess(444);
}
