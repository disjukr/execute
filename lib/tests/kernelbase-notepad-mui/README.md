# Native Notepad MUI resources

Run this optional Windows test against a test-enabled runtime. It requires
the locally installed System32 Notepad image and its en-US and ko-KR
companions. The fixture reads those files and serves their bytes from scratch
space. It does not modify the installed files.

```sh
ZIG=zig CHROME=chromium node lib/tests/kernelbase-notepad-mui/check.mjs BUILD
```

The guest loads the original menu, accelerators and string tables through
the production resource APIs. It also loads two DLLs with identical neutral
MUI metadata and distinct en-US string tables to verify satellite lookup
uses each DLL's path and keeps the three same-locale satellites independent.
A second run rejects a satellite with a changed checksum. A third run
validates fallback using a changed locale tag in a scratch copy of the
neutral resource configuration.
