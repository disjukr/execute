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

## Why the native build is not an Execute smoke fixture

The ordinary AMD64 build audited at Execute 5851c25 contains these eager
imports. The counts compare the actual PE import names with the stock
embedded provider's names under the same DLL identity. They do not assume
that resolving an API-set contract to a host DLL implements it in Execute.

| Image | Eager names | Exact stock names matched | Unmatched CRT contract names | Unmatched plain kernel32.dll names |
| --- | ---: | ---: | ---: | ---: |
| Control EXE | 48 | 13 | 29 | 6 |
| Probe DLL | 22 | 4 | 13 | 5 |

Both images eagerly request InitializeCriticalSection,
DeleteCriticalSection, Sleep, VirtualProtect, and VirtualQuery from
kernel32.dll. The control also eagerly requests FreeLibrary. CRT imports
include the startup and stdio families (for example _initterm,
__p___argv, and __stdio_common_vfprintf). The full native binaries therefore
cannot isolate one missing guest API.

FreeLibraryAndExitThread itself is looked up at runtime with GetProcAddress
in the control; it is not an eager import of either native binary. A failure
to load these native images is therefore not evidence that this specific
function is missing. Keep this fixture as the native oracle, rather than
counting a different loader failure as a guest regression pass.
