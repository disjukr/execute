# AMD64 Shell filesystem attributes

This portion of `SHGetFileInfoW` supports `SHGFI_ATTRIBUTES` on absolute
guest drive paths and validated physical absolute PIDLs, optionally
intersected with the caller's `SHGFI_ATTR_SPECIFIED` mask. It uses exactly
the existing guest filesystem Shell attribute model: `SFGAO_FILESYSTEM`
for actual files or directories, plus `SFGAO_FOLDER` and
`SFGAO_FILESYSANCESTOR` for an actual directory. Other attribute bits and
virtual namespace objects aren't modeled. No desktop, shortcuts, ACLs,
localized labels, icon metadata, relative paths, or host API calls are
inferred. Missing, inaccessible or unavailable metadata never succeeds.

The modifier `SHGFI_USEFILEATTRIBUTES` is not admitted for this operation
([documented flags](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shgetfileinfow)).
The test verifies caller-supplied Win32 attributes are ignored in the
real lookup, and incompatible flags don't cause a provider request.
Ordinary PE `SHGFI_ICONLOCATION` remains on its existing path.

The same fixture verifies `SHGFI_DISPLAYNAME` for admitted non-root
physical directories and no-dot filenames. It is the guest Shell item's
normal leaf spelling, not a guessed localized label. Directory dots
remain visible. File names containing a dot, guest volumes, and virtual
PIDLs aren't supported by this option: in particular, normal
extension-bearing files depend on extension display policy the provider
does not expose. Pinned Wine's leading-dot exception may admit a future
slice, but this implementation doesn't return those names. No registry
reading or writes are added. A failed
combined display/attributes query does not publish partial attributes.

```sh
node lib/tests/shell-fileinfo-attributes/build.mjs /tmp/execute-attrs
CHROME=/path/to/chromium node lib/tests/shell-fileinfo-attributes/check.mjs \
  /path/to/68af-with-tests /tmp/execute-attrs
```

The fixture reuses the same authored guest file/directory dataset for
Node/Wasm and the real Chromium guest metadata bridge. It covers output
canaries, explicit masks, the previous binary, a denied directory,
unavailable/missing metadata, and a filesystem PIDL whose backing
entry disappears between parsing and inspection.
