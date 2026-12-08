# AMD64 guest software-exception acceptance

Build Execute with `--with-tests`. Run this isolated, intentionally unsupported
probe against current builds:

```sh
ZIG=/path/to/zig CHROME=/path/to/chromium \
  node lib/tests/guest-exception/check.mjs OUTPUT --expect-missing
```

Omit `--expect-missing` for strict positive acceptance. An absent Chromium
configuration runs only the Node/Wasm side; the browser command above uses a
real initial process Worker with the same unmodified assets. The standard
build and test suite are unchanged. No Windows system DLLs, debug process,
binary patching, injected transport errors, authored heap fault, or exception
shim is required. Fixture PEs are rebuilt using the existing Zig/Clang
Windows AMD64 toolchain.

| Guest PE | Strict acceptance |
| --- | --- |
| `control.exe` | Read live guest PID/TID and return 42. |
| `delay-observe.exe` | The real linked delay importer finds neither target DLL nor function, invokes the ordinary guest system callback once, delivers the DLL ASCII name plus function ASCII name or ordinal 73, and uses the callback's replacement (42). |
| `unhandled.exe` | Public `RaiseException` reaches second chance unhandled and that guest exits with the original unsigned status `0x80000100`. Neither advance past RaiseException nor a generic loader failure is accepted. |
| `nested.exe` | The guest `__except` filter sees the original noncontinuable two-slot record on its own emulated thread: exact raw values, actual CONTEXT RIP/RSP, and a raising PC in `kernelbase.dll`. Then the inner `__finally` runs once during unwind, and control reaches the landing handler (42), not the instructions after the raise. |
| `delay-raise.exe` | Same real nested handler outcome through `ResolveDelayLoadedAPI` → `kernel32.dll!DelayLoadFailureHook`, using a real linker-generated descriptor for the absent DLL and validating both named and ordinal callbacks. |

The two nested programs contain compiler-generated AMD64 `.pdata` and
`.xdata` plus the `ntdll.dll!__C_specific_handler` import. The expected-red
mode does not accept unrelated failure. On the baseline, both controls run;
the other direct tests stop at missing `kernel32.dll!RaiseException` and
the delay case at missing `kernel32.dll!DelayLoadFailureHook`, before any
exception is dispatched. Verified on Node/Wasm and Chromium Worker using
the unchanged 93bf164 integration artifact (Wasm SHA-256 starts e990552d).

## Pinned source and honest runtime steps

Source: vendored Wine 6a4bd25. `dlls/kernel32/kernel32.spec` imports the
KERNELBASE hook; `dlls/kernelbase/loader.c` passes an `EXCEPTION_WINE_STUB`
record with code 0x80000100, the noncontinuable flag, and exactly two
pointer-size slots. Slot 0 is the DLL name VA; slot 1 is either the function
name VA or the zero-extended ordinal. `dlls/kernelbase/debug.c` builds
`EXCEPTION_RECORD`, bounds the parameter count and calls `RtlRaiseException`.
On AMD64 the latter captures guest context, sets exception address and context
IP to the original caller's return address, and enters guest dispatch.
`dlls/ntdll/exception.c` orders vectored notification before frame handlers;
`dlls/ntdll/unwind.c` implements the C language-handler and filter calls;
`dlls/ntdll/signal_x86_64.c` implements dispatch, unwind, and restoration.
The unhandled path carries the original exception code to guest termination.
Do not mistake Wine's diagnostic “aborting” text for a substitute for dispatch.

Current Execute ingredients:
- The existing AMD64 `RtlCaptureContext` guest PE routine captures true
  GPR/XMM/control state, and context-data APIs copy or inspect guest records.
  Neither can restore a live interrupted frame.
- Wine's bounded guest `RtlVirtualUnwind` / lookup can interpret static PE
  runtime-function metadata and registered dynamic tables (including growable
  lists and guest function-table callbacks). `RtlWalkFrameChain` provides
  inspected read-only frames. Dynamic unwind registration is **not** VEH
  registration, and finding a handler pointer is **not** invoking a handler.
- `enter_guest_callback` currently constructs a guest frame with a synthetic
  return gate, calls on the owner thread, and restores the saved emulated state
  on normal return. Its browser-side fault is a terminal diagnostic, not an
  exception delivery/continuation API. Its existing short instruction budget
  is not enough justification to compute or resume an exception landing.
- Wine's current `LdrResolveDelayLoadedAPI` port already passes the DLL name
  and the distinct ordinal/name values to the foreground guest system
  callback. It is now a proven ingress for the fixture, not proof of unwind.
- Bundled public `RaiseException`, `RtlRaiseException`, `NtRaiseException`,
  guest VEH dispatch/registration, `__C_specific_handler`, `RtlUnwindEx`,
  and `NtContinue`/live restore are not implemented as a complete path.
  ADVAPI32 separately imports both the hook and `RaiseException`; providing
  one symbol cannot establish pristine stock DLL cohabitation.

A first positive opt-in milestone should target **software raises within an
ordinary single AMD64 guest thread**, not emulator faults or GUI handlers:

1. Bind actual Wine frontends and the guest AMD64 record construction/capture
   portions; establish paired guest exception record/captured context on the
   active thread with exact ABI and checked guest spans. Preserve pointer
   identity and ordinal values without interpreting them as host pointers.
2. Use the real Wine frame-search and second-pass unwind semantics (including
   C filter and finally conventions and nonvolatile register preservation).
   Validate the current guest stack interval and monotonic frame progress,
   image ownership and executable range of each handler, and the bounded
   metadata/scope table against the mapped module. Release memory/loader locks
   before dispatch re-enters guest code. An unhandled process ends with the
   original code; an invalid or unsupported frame remains a distinct failure.
3. Implement a controlled nonlocal resume on the *same active emulated
   thread*: validate the intended guest context/stack/target; commit it once
   at the owning runtime loop and resume at the chosen exception landing.
   Do not use native host continuation. The bounded normal callback API still
   returns via its synthetic gate and restores its saved registers only when
   the callback actually returns. Begin with the direct nested/unhandled tests.
4. A delay exception must cross a real boundary in Execute: Wasm loader code
   synchronously entered guest code under a synthetic return address. Preserve
   the original guest continuation in a thread-owned protected bridge record,
   unwind through it only using the attested caller context, and propagate
   the nonlocal transfer out of that specific adapter frame without running
   its normal-return restore. No arbitrary search through host frames, guest
   metadata for synthetic gate addresses, lock leakage, or resumed stale
   callback. Only then turn the delay exception cases green. Keep pending
   exception state thread-owned and retire it on unwind/termination.

Add real same-process VEH ordering/registration, debugger first chance,
continuable/multiple nested raises, foreign-thread and malformed-context
tests before claiming general SEH. This fixture does not itself change the
runtime, enable any new PE exports, or claim Notepad starts.
