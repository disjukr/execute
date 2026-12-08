# AMD64 synchronous guest file import proof

The three freestanding PE fixtures import the same synchronous
CreateFileW, ReadFile, and WriteFile entry points through Kernel32,
KernelBase, or the exact UCRT API-set. The pre-forward runtime
genuinely succeeds through Kernel32 while both other routes fail before
entry. The existing provider is not changed by these tests.

Run on Node 24 with Zig 0.16 and the pinned Wine headers:

    ZIG=/path/to/zig node lib/tests/kernelbase-synchronous-files/build.mjs /tmp/guest-file-fixtures
    CHROME=/path/to/chromium node lib/tests/kernelbase-synchronous-files/check.mjs RUNTIME /tmp/guest-file-fixtures --expect-missing

Use `--expect-missing` only on the unmodified runtime: it requires
literal missing export errors for KernelBase and the API-set, while
running the complete existing Kernel32 behavior. A candidate is exercised
through all three routes without that option. Node verifies named and assigned ordinal binding
identity; Chromium verifies actual guest writes and reads against the
unmodified guest adapter with a fresh author-created in-memory map.
The test has no path to real host files.

Within scope: ordinary synchronous files, opening/creating, read-only
and write-capable providers, missing, sharing, denied write, closed handle,
partial read and EOF, byte and output-count verification, LastError, and
explicit rejection of the unimplemented OVERLAPPED mode. Unsupported
security descriptors, flags, template handles and file types are neither
tested nor supplied. This does not add a file provider or claim broader
Win32 compatibility.
