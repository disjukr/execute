# Ordinary guest Windows full paths

This focused test builds real AMD64 Win32 imports of `GetFullPathNameW`
from `kernelbase.dll` and `api-ms-win-core-file-l1-1-0.dll`. The latter
uses the ordinary guest API-set namespace. It checks all four KernelBase
PEs on the same Wasm/browser runtime, a previous known-missing runtime,
and prior ordinal/name/forwarder stability.

The compact implementation performs lexical Windows resolution only.
It never calls a filesystem provider, takes directory authority, follows
a symbolic link, maps a host path, or invokes Wine's Unix path branch.
The guest current drive/directory and any other-drive environment entry
are read under one existing guest PEB lock. Supported paths include
standard drive absolute and relative paths, ordinary complete UNC shares,
and local device paths. For both `\\?\` and `\\.\`, Windows collapses
separators and dot components up to the four-character prefix. This
calculation grants no file access. Device I/O and extended-path opens have
their own rules. Incomplete ordinary UNC roots, legacy DOS device names,
unsupported per-drive values, and non-drive guest CWDs remain outside
this test's supported scope. A nonempty unsupported call clears
the optional file-part pointer and leaves the output buffer untouched.

The C probe checks UTF-16 units, NUL, bounded lengths, ordinary relative
and UNC paths, directory/file-part offsets, aliasing, and exact rejection
scope. LastError checks characterize this scoped guest implementation, not
undocumented native behavior across Windows versions. The optional
`env` mode additionally uses a genuine ordinary guest environment setter,
if present, to exercise process-local other-drive entries and leaves host
environment untouched. Do not use `env` on a runtime lacking that export;
it intentionally fails rather than faking the entry or changing the PEB.

```sh
D=lib/tests/kernelbase-full-path
ZIG=zig node "$D/build.mjs" /tmp/kb-full-path-pe /path/to/pinned/wine --build-assets
node "$D/check-abi.mjs" /path/to/ordinary-before /tmp/kb-full-path-pe
node "$D/check.mjs" /path/to/ordinary-before /tmp/kb-full-path-pe prior
node "$D/check.mjs" /path/to/ordinary-before /tmp/kb-full-path-pe
CHROME=chromium node "$D/check-browser.mjs" /path/to/ordinary-before /tmp/kb-full-path-pe prior
CHROME=chromium node "$D/check-browser.mjs" /path/to/ordinary-before /tmp/kb-full-path-pe
```

The PE asset switch uses the normal PE builders but does not rebuild or
replace Wasm. For integrated runtime tests use the exact matching
ordinary images; don't combine unrelated runtime versions.
