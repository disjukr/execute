# Private one-page broker fixture

With Zig 0.16.0 and Poppler, run against the verified archived ordinary
runtime, exact opt-in GDI page DLL, and pinned Wine source:

```sh
ZIG=zig node lib/wine/print/worker-page-fixture/check.mjs BUILD GDI_PAGE_DLL WINE_SOURCE
```

Only temporary copies of existing Execute worker assets are modified. The
one-page AMD64 PE links the existing private GuiRequest thunk and submits
one fixed printable BGRX snapshot from the opt-in printer HDC. The test-only
selector allows only the digest-pinned fixture and exact selected GDI DLL,
checks and copies the fixed 956-byte record, and hands only the writable
page bytes to the live broker's memory transaction. The existing request
releases mapping before waiting. No file or printer route is intercepted.

Both Execute workers really execute as Node workers under the fixture shim.
The harness explicitly selects finish or abort; these are not guest Win32
print APIs. This asserts decoded blue/white PDF pixels, staged-only data
before commit, abort without output and disabled or wrong-digest rejection.
Nothing is wired to default assets, a host sink, Chrome or Windows.
