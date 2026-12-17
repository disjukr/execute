/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine's SH*LocalizedName exports are stubs. Use its profile implementation
 * to update the same per-folder desktop.ini records as Windows. */
struct localized_item {
    WCHAR path[MAX_PATH], folder[MAX_PATH], ini[MAX_PATH];
    const WCHAR *section, *key;
    DWORD attributes;
    BOOL directory;
};

static HRESULT localized_error(void)
{
    DWORD error = GetLastError();
    return error ? HRESULT_FROM_WIN32(error) : E_FAIL;
}

static HRESULT localized_item_path(struct localized_item *item, const WCHAR *path)
{
    if (!shell_exec_path(path, item->path, FALSE)) return E_INVALIDARG;
    UINT len = shell_path_length(item->path);
    if (len > 3 && item->path[len - 1] == '\\') item->path[--len] = 0;
    DWORD attr = GetFileAttributesW(item->path);
    if (attr == INVALID_FILE_ATTRIBUTES) return localized_error();

    item->directory = !!(attr & FILE_ATTRIBUTE_DIRECTORY);
    if (item->directory) {
        item->section = L".ShellClassInfo";
        item->key = L"LocalizedResourceName";
    } else {
        while (len && item->path[len - 1] != '\\') --len;
        item->section = L"LocalizedFileNames";
        item->key = item->path + len;
        /* An INI key must not introduce another entry or section. */
        if (!*item->key || *item->key == ';' || *item->key == '[') return E_INVALIDARG;
        for (const WCHAR *p = item->key; *p; ++p) if (*p == '=') return E_INVALIDARG;
        if (len > 3) --len;
    }
    if (len + ARRAYSIZE(L"\\desktop.ini") > MAX_PATH)
        return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
    for (UINT i = 0; i < len; ++i) item->ini[i] = item->folder[i] = item->path[i];
    item->folder[len] = 0;
    if (item->ini[len - 1] != '\\') item->ini[len++] = '\\';
    shell_strcpy(item->ini + len, L"desktop.ini");
    item->attributes = item->directory ? attr : GetFileAttributesW(item->folder);
    if (item->attributes == INVALID_FILE_ATTRIBUTES) return localized_error();
    return S_OK;
}

static HRESULT localized_attributes(const WCHAR *path, DWORD current, DWORD required)
{
    if ((current & required) == required) return S_OK;
    if (SetFileAttributesW(path, (current & ~FILE_ATTRIBUTE_NORMAL) | required)) return S_OK;
    /* Embedders can expose writable files without an attribute setter. */
    DWORD error = GetLastError();
    if (error == ERROR_NOT_SUPPORTED || error == ERROR_CALL_NOT_IMPLEMENTED) return S_OK;
    return error ? HRESULT_FROM_WIN32(error) : E_FAIL;
}

HRESULT WINAPI SHSetLocalizedName(PCWSTR path, PCWSTR module, int resource)
{
    if (!module || !*module) return E_INVALIDARG;
    struct localized_item item;
    HRESULT hr = localized_item_path(&item, path);
    if (FAILED(hr)) return hr;
    WCHAR value[MAX_PATH + 16], digits[10];
    UINT n = 0, count = 0;
    value[n++] = '@';
    for (; *module; ++module) {
        if (*module == '\n' || *module == '\r') return E_INVALIDARG;
        if (n >= MAX_PATH) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
        value[n++] = *module;
    }
    value[n++] = ',';
    if (resource > 0) value[n++] = '-';
    UINT magnitude = resource < 0 ? 0u - (UINT)resource : (UINT)resource;
    do { digits[count++] = '0' + magnitude % 10; } while ((magnitude /= 10));
    while (count) value[n++] = digits[--count];
    value[n] = 0;

    /* Start a new profile as UTF-16 so a guest with a different ANSI code
     * page can round-trip filenames. Preserve any existing file's encoding. */
    if (GetFileAttributesW(item.ini) == INVALID_FILE_ATTRIBUTES) {
        HANDLE file = CreateFileW(item.ini, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            const WCHAR bom = 0xfeff;
            DWORD bytes = 0;
            if (!WriteFile(file, &bom, sizeof(bom), &bytes, NULL)) hr = localized_error();
            else if (bytes != sizeof(bom)) hr = HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
            if (!CloseHandle(file) && SUCCEEDED(hr)) hr = localized_error();
            if (FAILED(hr)) return hr;
        } else if (GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS) {
            return localized_error();
        }
    }
    if (!WritePrivateProfileStringW(item.section, item.key, value, item.ini)) return localized_error();
    DWORD attrs = GetFileAttributesW(item.ini);
    if (attrs == INVALID_FILE_ATTRIBUTES) return localized_error();
    hr = localized_attributes(item.ini, attrs, FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
    if (FAILED(hr)) return hr;
    return localized_attributes(item.folder, item.attributes, FILE_ATTRIBUTE_READONLY);
}

HRESULT WINAPI SHGetLocalizedName(PCWSTR path, PWSTR module, UINT size, int *resource)
{
    if (!module || !size || !resource) return E_INVALIDARG;
    struct localized_item item;
    HRESULT hr = localized_item_path(&item, path);
    if (FAILED(hr)) return hr;
    module[0] = 0;
    *resource = 0;
    WCHAR value[MAX_PATH + 16];
    UINT len = GetPrivateProfileStringW(item.section, item.key, L"", value, ARRAYSIZE(value), item.ini);
    if (!len) {
        if (!item.directory && !(item.attributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM))) return E_INVALIDARG;
        return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    }
    if (len >= ARRAYSIZE(value) - 1 || value[0] != '@') return E_FAIL;
    UINT pos = len;
    while (pos && value[pos - 1] != ',') --pos;
    if (pos < 3) return E_FAIL;
    UINT module_len = pos - 2;
    BOOL negative = value[pos] == '-';
    if (negative || value[pos] == '+') ++pos;
    if (pos == len) return E_FAIL;
    UINT magnitude = 0, limit = negative ? INT_MAX : INT_MAX + 1u;
    while (pos < len) {
        UINT digit = value[pos++] - '0';
        if (digit > 9 || magnitude > (limit - digit) / 10) return E_FAIL;
        magnitude = magnitude * 10 + digit;
    }
    *resource = negative ? (int)magnitude : (int)(0u - magnitude);
    UINT copy = module_len < size ? module_len : size - 1;
    for (UINT i = 0; i < copy; ++i) module[i] = value[i + 1];
    module[copy] = 0;
    return copy == module_len ? S_OK : HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
}

HRESULT WINAPI SHRemoveLocalizedName(PCWSTR path)
{
    struct localized_item item;
    HRESULT hr = localized_item_path(&item, path);
    if (FAILED(hr)) return hr;
    WCHAR buf[4];
    if (!GetPrivateProfileStringW(item.section, item.key, L"", buf, ARRAYSIZE(buf), item.ini))
        return S_OK;
    if (!WritePrivateProfileStringW(item.section, item.key, NULL, item.ini)) return localized_error();
    if (GetPrivateProfileStringW(item.section, NULL, L"", buf, ARRAYSIZE(buf), item.ini)) return S_OK;
    if (!WritePrivateProfileStringW(item.section, NULL, NULL, item.ini)) return localized_error();

    /* Windows drops the file when the last entry goes away. Never remove
     * an INI with other data, including comments or unrecognized sections. */
    HANDLE file = CreateFileW(item.ini, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        WCHAR data[2];
        DWORD size;
        BOOL empty = ReadFile(file, data, sizeof(data), &size, NULL) &&
                     (!size || (size == sizeof(WCHAR) && (data[0] == 0xfeff || data[0] == 0xfffe)));
        if (CloseHandle(file) && empty) DeleteFileW(item.ini);
    }
    return S_OK;
}
