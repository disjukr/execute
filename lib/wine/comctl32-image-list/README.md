# Opt-in Common Controls image lists

None of these isolated diagnostics alters Execute's normal build or Shell
module routing.

```sh
node lib/wine/comctl32-image-list/check.mjs /tmp/execute-tests
ZIG=zig CHROME=chromium node lib/wine/comctl32-image-list/check-raster.mjs \
    /tmp/execute-tests /path/to/pinned-wine-build/dlls
```

The metadata variant owns empty `ILC_COLOR32` lists with a real COM interface
identity (`IUnknown`/`IImageList`). Named handle APIs validate live registry
membership. The Win32 owner can retire its original reference once; a COM
reference can keep the object alive. No stale-address guarantee follows
reuse of an ordinary heap address.

The raster variant adds named and COM Add/Draw over same-plane pinned Wine
GDI. Add snapshots an anonymous 32-bit BI_RGB strip of whole tiles from an
unselected source using ordinary SRCCOPY, without dereferencing the caller's
borrowed DIB pointer. Only opaque BGRX with high byte zero is supported.
Draw writes real pixels through GDI and uses paired clipping. The guest
owner thread owns all raster handles; all unsupported combinations fail.

`--alpha-pair` instead enables a private staged pair, then validates exact
premultiplied caller-authored BGRA and publishes both lists atomically.
Packets contain 1–4 successive DWORD pixels, low first, and the producer
premultiplies once with no AND mask merged in. Neither a raw source pointer
nor a borrowed DIB is accepted. A borrower cannot retire or mutate either
list; a retained COM reference lives after retirement. Draw is deliberately
disabled in this staging-only test variant.

`--alpha-draw` enables actual `GdiAlphaBlend` through the same pinned Wine
module for alpha pairs, to a same-plane anonymous DIB selected into a typed
memory DC with A255 on all touched pixels, without scaling. The AMD64
fixture checks exact rendered pixels with known 16/32px document-icon
samples, opaque/transparent pixels, two backgrounds, negative and
right/bottom clipping, rejected nonopaque destinations and owner lifetime.
This is not HICON, window/canvas, legacy mask or Shell #71/#77 coverage.

`--expect-no-alpha` verifies the missing AlphaBlend callback on a BitBlt-only
runtime; `--expect-no-bitblt` checks the older analogous BitBlt boundary.
For a read-only downstream diagnostic handoff, set
`EXECUTE_COMCTL_ALPHA_FIXTURE_DIR` to an existing empty directory and run
`--alpha-draw`. The verified fixture writes exact dependencies and a SHA
manifest without overwriting existing files. The handoff Kernel32 includes
genuine bundled GetModuleHandleW/GetProcAddress gates; unused imports
trap. These files are only diagnostic artifacts, not deployable DLLs.

For the separate Shell #71 fixture only, set
`EXECUTE_COMCTL_SHELL71_FIXTURE=1` as well as
`EXECUTE_COMCTL_ALPHA_FIXTURE_DIR=/path/to/existing-empty-directory`
and pass `--alpha-draw` to `check-raster.mjs`. This adds trap-only
Kernel32 slots needed to satisfy the full diagnostic Shell DLL's eager
IAT, but not exercised by its image-list implementation:
CreateProcessW, CreateThread, GetCurrentProcessId, GetEnvironmentVariableW,
GetLastError, GetModuleFileNameW, GlobalFree, GlobalSize, LocalAlloc,
LocalFree, SetLastError, WaitForSingleObject. Any call traps at entry.
The actual guest resolver/allocator gates and pinned Wine graphics DLLs
are unchanged. Do not supply these peers to any installed Windows app.
