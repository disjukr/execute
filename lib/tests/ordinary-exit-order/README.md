# Ordinary guest thread exit and DLL continuation

Run this standalone Chromium test from the repository root. Use the tools
pinned by `mise.toml` and a local headless Chrome or Chromium binary. With
those tools on PATH, build an ordinary runtime from this same checkout:

```sh
git submodule update --init vendor/wine vendor/unkernel
pnpm install --frozen-lockfile
work=$(mktemp -d)
D=lib/tests/ordinary-exit-order
node lib/build.js "$work/runtime"
node "$D/build.mjs" "$work/pe"
CHROME=chromium node "$D/check-browser.mjs" "$work/runtime" "$work/pe"
```

`ZIG` may select the same pinned Zig by absolute path. The probe EXE and
companion DLL are generated from the authored sources here, with Zig's
Windows headers and a fixed PE timestamp. No Windows SDK, Windows binaries,
or checked-in test binaries are needed. The test reads the ordinary runtime
and this checkout's `process-group.js`; it requires neither `--with-tests`
nor opt-in runtime features. It starts a loopback server and a temporary
headless browser profile. A pass prints the ordered observations below.

- **T, exit 42:** An AMD64 EXE dynamically loads a companion DLL with real PE
  TLS and DllMain. A new thread calls ordinary `ExitThread` from the DLL.
  The main thread sees `STILL_ACTIVE` and a wait timeout during FLS cleanup,
  then the exact 32-bit thread status after FLS, TLS, and DllMain detach,
  in that order. A preexisting sibling remains alive and exits independently.
- **P, exit 43:** The last thread calls `ExitThread`. Process exit preserves
  that status and reports FLS, TLS, and DllMain process cleanup in order.
- **R, exit 42:** A Worker blocked in an EXE callback holds a real return
  address in the dynamically loaded DLL, identified by ordinary
  `RtlPcToFileHeader`. The Worker resumes into the DLL, validates the callback
  result and TLS, then follows the normal thread exit path. A stack address
  is a negative loader-index query.

This checks ordinary thread exit and a known live DLL continuation, not
`FreeLibrary`, `FreeLibraryAndExitThread`, PE unmapping, Worker storage
reclamation, data-section classification, or enumeration of all live code
references.
