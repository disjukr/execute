# AMD64 Shell filesystem attributes

This portion of `SHGetFileInfoW` supports `SHGFI_ATTRIBUTES` on absolute
guest drive paths and validated physical absolute PIDLs, optionally
intersected with the caller's `SHGFI_ATTR_SPECIFIED` mask. It uses exactly
the existing guest filesystem Shell attribute model: `SFGAO_FILESYSTEM`
for actual files or directories, plus `SFGAO_FOLDER` and
`SFGAO_FILESYSANCESTOR` for an actual directory. Desktop and This PC
are virtual folder PIDLs. Missing or inaccessible physical metadata fails.

The modifier `SHGFI_USEFILEATTRIBUTES` is not admitted for this operation
([documented flags](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shgetfileinfow)).
The test verifies caller-supplied Win32 attributes are ignored in the
real lookup, and incompatible flags don't cause a provider request.
Ordinary PE `SHGFI_ICONLOCATION` remains on its existing path.

The same fixture verifies `SHGFI_DISPLAYNAME` for guest drive roots,
directories, files and the desktop. Directory dots and leading dots remain
visible. The guest Explorer setting `HideFileExt` and the associated
file class's `NeverShowExt` value can hide the final file extension.
Without a registry policy, the file keeps its full name.

```sh
node lib/tests/shell-fileinfo-attributes/build.mjs /tmp/execute-attrs
CHROME=/path/to/chromium node lib/tests/shell-fileinfo-attributes/check.mjs \
  /path/to/runtime-with-tests /tmp/execute-attrs
```

The fixture reuses the same authored guest file/directory dataset for
Node/Wasm and the real Chromium guest metadata bridge. It covers output
canaries, explicit masks, registry extension policies, a denied directory,
unavailable/missing metadata, and a filesystem PIDL whose backing
entry disappears between parsing and inspection.
