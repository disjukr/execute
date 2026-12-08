# Ordinary guest borrowed module lookup

A standalone Chromium test for existing `GetModuleHandleW` and
`RtlPcToFileHeader` lookups. It uses an authored AMD64 DLL and an unmodified
ordinary Execute runtime, not the private loader diagnostics.

From the repository root, with the tools pinned in `mise.toml` on PATH:

```sh
git submodule update --init vendor/wine vendor/unkernel
pnpm install --frozen-lockfile
work=$(mktemp -d)
D=lib/tests/ordinary-module-lookup
node lib/build.js "$work/runtime"
node "$D/build.mjs" "$work/pe"
CHROME=chromium node "$D/check-browser.mjs" "$work/runtime" "$work/pe"
```

The DLL is available in the guest file catalog before it is loaded. The main
thread and an existing Worker both see name and full-path misses before the
single explicit `LoadLibraryW` call. The authored DLL logs its process attach
once. Both threads then get the same image for the basename (including case
folding and omitted extension), qualified path, and known code and data
addresses. A different qualified path and the stack are lookup negatives.
The name lookup result and thread LastError are checked on success and miss.

This fixture observes borrowed lookup only. It does not request a counted or
pinned handle, measure reference counts, unload the DLL, or implement or test
`GetModuleHandleExW`. Address matches are loader-index observations, not
ownership or lifetime guarantees.
