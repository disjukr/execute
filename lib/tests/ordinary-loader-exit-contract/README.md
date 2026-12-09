# Native FreeLibraryAndExitThread oracle

This independently measures the [documented Win32 contract](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-freelibraryandexitthread)
using a dedicated AMD64 control EXE and companion test DLL. Run on Windows with
Zig installed, using a scratch output directory:

```powershell
pwsh -NoProfile -File lib/tests/ordinary-loader-exit-contract/run-native.ps1 -Output ./build/native-loader-exit-oracle
```

Each case runs in a fresh process. The worker passes a counted reference from
`LoadLibraryW` to `FreeLibraryAndExitThread`. The control joins the thread,
compares the full exit code, verifies the caller did not resume, and observes
the DLL name and explicit detach count. The DLL only increments a counter
owned by the control program on detach.

- `retained`: the control's independent reference keeps the DLL mapped after
  the worker exits. Detach occurs exactly once only when the control releases it.
- `final`: the worker's reference is the only one. The DLL name is absent when
  the worker exits and one explicit detach was observed.

The continuation under test resides in the control EXE. The test never calls a
function pointer from an unloaded image. It does not test invalid handles,
cross-process unloading, or an Execute guest implementation.
