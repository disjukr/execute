# Common-dialog printing boundary

The optional file-picker capsule must not export pretend PageSetup/Print
handlers to satisfy an eager import. The known AMD64 Notepad direct imports
include both `PageSetupDlgW` and `PrintDlgExW`, so file-picker tests and an
improved Shell32 import count alone cannot justify enabling a default
COMDLG32 redirect. A guest provider must exist before the corresponding
direct route is activated, and an interactive operation must not be
misreported as a successful selection or user cancellation.

## Headless metadata route

The documented `PSD_RETURNDEFAULT` and `PD_RETURNDEFAULT` paths request
settings but display no UI. They are a viable first real tranche when
the embedding explicitly selected a guest default PDF profile; there is
no implicit device. Validate the exact wide structure size, flags, owner as
required by the API (live guest HWND for PrintDlgExW), and NULL input
`hDevMode` and `hDevNames` for the default route. A future dialog route
that accepts existing handles must validate them under `GlobalLock` and
`GlobalSize`, never dereference foreign private driver bytes, and preserve
caller-owned handles on failure.

Reuse the print metadata helpers to marshal the provider's actual
`DEVMODEW` and `DEVNAMES` into separate caller-owned movable HGLOBALs.
Set `DN_DEFAULTPRN` only if this provider is explicitly the guest default.
For PageSetup, stage real portrait/landscape paper size, printable margins
and explicit units (or actual guest locale if no units are specified).
For Print, validate page-range and property-sheet parameters before accepting
them. Commit both handles and output fields together after validation and
resource allocation; on any failure free temporary handles and leave caller
state unchanged. `PD_RETURNDC` and `PD_RETURNIC` require real, separately
typed printer/measurement DC support; they must not return a borrowed
window/memory DC, imaginary handle or successful null.

- PageSetup without a configured default returns FALSE with
  `PDERR_NODEFAULTPRN` in COMDLG's existing per-thread error storage.
- Pinned Wine PrintDlgExW's default lookup failure returns `E_FAIL` and
  `PDERR_NODEFAULTPRN`; invalid owners/size/flag combinations have distinct
  validation failures. Treat headless success as settings retrieval, not
  user approval or completion of a print job. Verify native output-field
  behavior, including `dwResultAction`, before claiming parity.
- When an actual operation is unsupported (e.g. callbacks, templates,
  ranges/preview or DC requested but unavailable), reject it explicitly.
  Only an actual user action can return the interactive cancel result.

## Interactive output route

Provide an explicit guest selector that returns an authorized profile,
paper/orientation/margins and supported print options, with independent
canceled, unavailable and failed outcomes. Do not run a host dialog or
enumerate host queues. Use one cancellation token per invocation and
dispose of any owned provider resources before returning. The PageSetup
cancel ABI is FALSE with zero extended error; the PrintDlgEx cancel ABI
is S_OK with `PD_RESULT_CANCEL`. An accepted `PD_RESULT_PRINT` can return
selected settings/DC but does not mean anything was printed.

Actual guest drawing, as in Notepad, targets a genuine printer raster DC
from `CreateDCW`/PrintDlgEx or a query-only information DC. GDI owns the
font/transform/clip and StartDoc→StartPage→EndPage→EndDoc behavior; COMDLG
must not duplicate that work. The print service accepts immutable
full-sheet RGBA with exact paper geometry, stages private PDF bytes and
publishes only after successful EndDoc with a caller-selected transactional
writer. Do not silently emit to the host, make destination selections on the
user's behalf, or claim a fake printer. Existing provider and PDF
implementations under `lib/wine/print` are isolated building blocks, not an
already connected print subsystem.

Acceptance tests should distinguish absent provider, unsupported mode,
canceled selector, verified headless metadata, buffer/handle allocation
rollback, verified DC request, and end-to-end two-page rendered PDF with
rollback on failure. Until then, these APIs remain absent from the fallback
capsule, not present as load-only stubs.

Contracts: [Page Setup dialog](https://learn.microsoft.com/en-us/windows/win32/dlgbox/page-setup-dialog-box),
[PRINTDLGEXW](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-printdlgexw),
[PrintDlgExW](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/nf-commdlg-printdlgexw),
[CommDlgExtendedError](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/nf-commdlg-commdlgextendederror),
[Printer DC](https://learn.microsoft.com/en-us/windows/win32/printdocs/printer-output).
