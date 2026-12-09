# Private printer HDC into an in-memory PDF

Run with Zig and Poppler available:

```sh
ZIG=zig node lib/wine/print/printer-page-pdf-fixture/check.mjs BUILD OPT_IN_GDI_DLL [PRINT_PROFILE_MODULE]
```

The opt-in GDI DLL must include the printer HDC page fixture. The optional
module path lets the test use a separate verified checkout of the private
PDF profile chain before those changes are combined; when present in the
same checkout the default sibling module suffices.

An authored AMD64 guest draws two clipped pages in one **private printer
HDC**, not a memory or window DC. It copies each page through the private
snapshot API. Two exact, fixed-size fixture-local `WriteFile` records are
captured entirely in memory by the harness. The original profile/PDF service
then validates the matching geometry, stages the pages, and commits to an
in-memory sink. Poppler verifies actual PDF size, colors, and white margins,
and a separate transaction aborts after staging real guest pixels. This is
not a Win32 print API, runtime broker, real printer output, or browser test.
