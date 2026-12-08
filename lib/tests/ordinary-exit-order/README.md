# Ordinary guest thread-exit ordering

This detached fixture uses the unmodified ordinary AMD64 Execute runtime. It
does not provide a new export or test override. Compile and run from this
directory (both written paths are scratch):

```sh
ZIG=/path/to/zig node build.mjs /tmp/execute-exit-fixture
CHROME=/path/to/chrome node check.mjs /path/to/ordinary-runtime /tmp/execute-exit-fixture
```

The EXE opens a separate authored PE DLL through the existing
`LoadLibraryW` path. That DLL has a real static TLS directory, a TLS callback
and a DllMain entry point. In the threaded case a sibling is running before
the load. The target thread begins inside the newly mapped DLL and calls
ordinary `ExitThread`. Its FLS callback exposes a bounded wait to the main
thread. The main thread sees an unsignaled target and `STILL_ACTIVE` during
that wait, then sees the exact 32-bit exit code after the FLS callback,
DLL TLS callback, and DllMain thread detach have completed in that order. The
sibling remains live through target completion and exits independently.
The test confirms the same DLL is still registered. Separately, a process
whose only thread calls `ExitThread` must report the supplied process exit
code after FLS and TLS/DllMain process shutdown.

This is a Chromium Worker oracle, not a synchronous Node/Wasm test.
Ordinary thread wait signaling is not evidence of library unmapping or the
later Worker stack/storage reclamation. No module is unloaded. The test does
not claim coverage for `FreeLibrary`, `FreeLibraryAndExitThread`, or running
or retained code pointers in an unloaded module.
