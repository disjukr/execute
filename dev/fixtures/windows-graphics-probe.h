/* SPDX-License-Identifier: MIT */
#include <windows.h>

static HMODULE load_system_library(const WCHAR *name)
{
    WCHAR path[MAX_PATH];
    UINT length = GetSystemDirectoryW(path, ARRAYSIZE(path));
    if (!length || length >= ARRAYSIZE(path) - 1) return NULL;
    path[length++] = L'\\';
    for (;;) {
        if (length == ARRAYSIZE(path)) return NULL;
        if (!(path[length++] = *name++)) break;
    }
    return LoadLibraryW(path);
}
