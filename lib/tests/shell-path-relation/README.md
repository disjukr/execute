# Shell32 ordinal 850 regression

The AMD64 Shell32 exposes the unnamed ordinal #850. There is no
Windows.Storage replacement, new host bridge, loader policy change, or
image-list, association, or UI dependency. For validated nonnull,
nonnegative string spans, the guest uses the exact existing
RtlCompareUnicodeStrings case-insensitive equality predicate behind
pinned Wine's CompareStringOrdinal, without adding another DLL.

A bounded read-only static comparison of Windows AMD64 10.0.26100.9949
found native COMDLG32 calls at RVA 0x259c7, 0x707d8 and 0x8115b through
eager IAT slot 0xc32e0. Its callers compare the result with 1. Shell32
RVA 0x242ed0 forwards through delay IAT 0x792a58 to Windows.Storage
ordinal #850, RVA 0xc3b70. The two declared inputs are a guest
UTF-16 string pointer or a low 16-bit legacy folder selector, and a
guest UTF-16 candidate string. Windows.Storage calls
CompareStringOrdinal with ignore-case enabled; it trims **one** terminal
backslash, requires a backslash boundary, and reports 1 for unrelated,
2 for equal, 12 for direct child, and 8 for deeper descendant.

The low-selector branch clears the CREATE bit before calling
SHGetFolderPathW; it does not insert DONT_VERIFY. The implementation respects
only the scoped folder providers already implemented in guest Shell32.
A caller-specified DONT_VERIFY bypasses existence checks, but not absence
of the configured path. Missing, denied or unsupported folder resolution
does not get an invented base path. Null candidate is declined by this
fixture rather than claiming behavior for invalid native pointers.
No paths are canonicalized or compared for security: aliases, dot
segments and symlinks are not resolved. Never route filesystem access or
permissions based on this result.

```sh
node lib/tests/shell-path-relation/build.mjs BUILD
node lib/tests/shell-path-relation/check.mjs RUNTIME BUILD PRIOR_RUNTIME
CHROME=chromium node lib/tests/shell-path-relation/check-browser.mjs RUNTIME BUILD PRIOR_RUNTIME
```

The same real AMD64 probe imports #850 by ordinal in Node/Wasm and
Chromium. It checks independent Unicode lexical relation cases and
compares the live two-provider request log to prove that only explicit
CSIDLs can reach the read-only guest registry/stat. Positive CREATE on
a present folder, negative CREATE on a missing folder, denied verify,
and explicit DONT_VERIFY are distinct. The prior ordinary Shell DLL
fails eager resolution. The new ordinary DLL preserves existing export
names, ordinals and forwarders, with only the new unnamed #850. It reuses
the existing NTDLL IAT entry without adding any import. No installed application
or native DLL is invoked.
