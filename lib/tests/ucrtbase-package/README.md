# Packaged C++ runtime coverage

Run the AMD64 CRT regression in a current guest runtime.

```sh
node lib/tests/ucrtbase-package/check.mjs BUILD
CHROME=chromium node lib/tests/ucrtbase-package/check-file.mjs BUILD
```

The file regression drives a writable in-memory host provider through the
ordinary Chromium broker. It checks buffered files, byte and wide-character
pushback, formatted output, positions, and an attached standard input handle.
It opens a stream through `msvcrt!fopen`, enters the critical section after
the 48-byte AMD64 `FILE`, and verifies that formatted output and
`_lock_file` share the same recursive lock.
The test also reopens a binary header for text append, reads across CRLF
boundaries and verifies Ctrl+Z, byte offsets, descriptor mode changes and
text-mode pipes. Wide text uses the current single-byte CRT locale. Unicode
ccs= streams, inherited descriptor blocks and console text remain separate
runtime work.

The file regression also checks the spell-checker's UCRT imports for
classification, overlap-safe wide moves, and secure binary stream opening.
The guest VM currently lacks guard page protection, so stack guard recovery
returns failure through Wine's `_resetstkoflw` implementation.
