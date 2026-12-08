# Common-dialog printing boundary

The optional file-picker capsule must not export pretend PageSetup/Print
handlers to satisfy an eager import. The known AMD64 Notepad direct imports
include both `PageSetupDlgW` and `PrintDlgExW`, so file-picker tests and an
improved Shell32 import count alone cannot justify enabling a default
COMDLG32 redirect. A guest provider must exist before the corresponding
direct route is activated, and an interactive operation must not be
misreported as a successful selection or user cancellation.

## Opt-in headless metadata route

The legacy test capsule built by `build-legacy-fixture.js` implements these
paths for real guest calls. Default loader routing and the separate
IFileDialog capsule do not include them. `ExecuteConfigureDefaultPrinter`
and `ExecuteClearDefaultPrinter` are private fixture binders; no host queue
is added, assumed or queried. A guest may use the returned DEVMODE and
DEVNAMES settings even after unbinding the profile.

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
PageSetup returns the profile's portrait paper size and physical minimum
margins in exactly one explicitly selected units system. It preserves the
user's requested margins. A locale-derived units default and landscape
profiles are not provided. The DEVNAMES output port is empty because no
destination is selected.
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
  user approval or completion of a print job. As in pinned Wine,
  successful `PD_RETURNDEFAULT` leaves `dwResultAction` and `hDC`
  untouched.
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

Run the explicit fixture with
`node lib/tests/file-dialog/check-print.mjs RUNTIME_BUILD CAPSULE_BUILD`
or `node lib/tests/file-dialog/check-browser.mjs RUNTIME_BUILD CAPSULE_BUILD --print`.
The remaining interactive/output acceptance criteria are cancellation,
real DCs, and an end-to-end two-page rendered PDF with rollback on failure.
Until then there is no default override and interactive/output requests
fail explicitly rather than returning pretend success.

Contracts: [Page Setup dialog](https://learn.microsoft.com/en-us/windows/win32/dlgbox/page-setup-dialog-box),
[PRINTDLGEXW](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-printdlgexw),
[PrintDlgExW](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/nf-commdlg-printdlgexw),
[CommDlgExtendedError](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/nf-commdlg-commdlgextendederror),
[Printer DC](https://learn.microsoft.com/en-us/windows/win32/printdocs/printer-output).
