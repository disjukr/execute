# Shell settings (ordinal 68)

The guest implements the read-only file-extension field of
[SHGetSetSettings](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetsetsettings).
On Windows 11 x64 10.0.26100.9949, the installed common dialog's direct call
uses SSF_SHOWEXTENSIONS with a zeroed 32-byte SHELLSTATE and reads bit 1
of its leading DWORD. The Windows.Storage implementation loads the
Explorer Advanced HideFileExt DWORD with inverted meaning: zero shows
extensions; nonzero hides them.

Read through the explicitly provided guest registry using KEY_QUERY_VALUE.
Missing, denied, incorrectly typed, or incorrectly sized configuration
leaves the caller's settings untouched. Preserve all other fields and
bits, including unknown mask bits. Set mode, other settings alone and
ShellState binary migration/defaults are not implemented; there is no
native or automatic host registry fallback.

The AMD64 fixture imports ordinal 68, checks its named alias, and tests
a zeroed native-shaped call and sentinel-filled fields in Node/Wasm and
Chromium. The configured provider gets exactly one read of HideFileExt
per successful key open and no write requests.
