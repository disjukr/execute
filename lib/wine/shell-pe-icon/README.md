# Opt-in PE-backed guest icon extractor proof

This directory is not part of the ordinary runtime, Shell32 exports, class
registration, `IShellFolder::GetUIObjectOf` or any image-list/cache provider.
The fixture explicitly creates an `IExtractIconW` for a supplied physical
guest PE pathname and a signed resource selector. It uses ordinary **read-only
guest** CreateFileW/ReadFile; the fixture broker admits only its authored paths.
No supplied image is loaded as a DLL or executable.

```sh
CHROME=/path/to/chromium node lib/wine/shell-pe-icon/check.mjs /tmp/execute-runtime
```

The checker cross-builds AMD64 with Zig, authors two real PE resources
(group IDs 3 and 37), links their resource fixture DLL, and runs the code in
Node/Wasm and optionally Chromium. It verifies both the ordinal traversal
(0/1) and negative resource ID (-37), then independently checks all pixels
of both 16px/32px images, including AND-marked partial alpha. It also tests
the exact COM ABI involving IUnknown, preserved reference ownership, owned
result buffers, malformed DIB, invalid resource directory, group pointing
to a missing image ID, denied/missing guest files, foreign paths and changed
file content between calls.

Only a bounded numeric resource directory with a single numeric language
per selected group/image, a distinct exact 16/32 alpha-bearing BGRA DIB per
group and a canonical absolute drive `.exe`/`.dll` path are admitted. The
16 MiB ceiling is specific to this **diagnostic** PE snapshot over the existing
sequential guest file read API; it is not an execution or filesystem limit.
PNG / scaling / named groups / multilanguage fallbacks are unimplemented.
Malformed/unsupported inputs do not publish fake pixels or alternate paths.

`GetIconLocation` supplies the exact PE location/index with `GIL_DONTCACHE`.
`Extract` checks the exact source and admitted sizes, revalidates the selected
resource and returns **S_FALSE** only when the caller can extract from the
documented physical location/index. It never invents a HICON. `-1` is not
admitted as a delegated icon selector because it is a count query for
`ExtractIcon`. A separate private fixture method extracts real selected image
bytes into the existing premultiplied decoder. No default, async,
association, virtual/folder or shortcut policies are advertised.

References: pinned Wine `dlls/shell32/folders.c` (IExtractIconW) and
`iconcache.c` (its consuming cache); Microsoft's
[IExtractIconW::Extract contract](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-iextracticonw-extract)
and [ExtractIcon selector contract](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-extracticonw).
A general typed HICON producer and atomic stable multi-size cache insertion
are separate prerequisites for real Shell ordinal #77.
