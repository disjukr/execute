/* SPDX-License-Identifier: MIT */
// Shlwapi's StrToIntExW calls StrToInt64ExW and only copies a successful
// result. Vary the branch at the beginning of each string and its length.
__declspec(dllimport) int StrToIntExW(const unsigned short *, unsigned, int *);

int start(void) {
    for (unsigned i = 0; i < 100000; ++i) {
        int n = 0;
        if (!StrToIntExW((i & 1) ? L"\t-42" : L" +65537", 0, &n)
                || n != ((i & 1) ? -42 : 65537)) return 1;
        if (!StrToIntExW(L"0xAb19", 1, &n) || n != 0xab19) return 2;
        if (StrToIntExW((i & 1) ? L"0x" : L"?", 1, &n) || n != 0xab19) return 3;
    }
    return 42;
}
